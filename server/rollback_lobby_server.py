#!/usr/bin/env python3
"""
Standalone Rollback Client Lobby & Matchmaking Server
- Zero external dependencies (Python 3 stdlib asyncio).
- Runs alongside MAME-Midway-GGPO on the same cloud VM using separate ports:
  * TCP Lobby & Matchmaking: 7078 (override with LOBBY_PORT)
  * UDP STUN & US Relay:     7005 (override with UDP_PORT)
"""

import asyncio
import ctypes
import json
import logging
import os
import socket
import struct
import time
import urllib.parse
import urllib.request
from typing import Dict, List, Optional, Set, Tuple

logging.basicConfig(
    level=logging.INFO,
    format="[%(asctime)s] [%(levelname)s] %(message)s",
    datefmt="%H:%M:%S",
)
logger = logging.getLogger("RollbackLobby")

LOBBY_PORT = int(os.environ.get("LOBBY_PORT", "7078"))
UDP_PORT = int(os.environ.get("UDP_PORT", "7005"))
VOICE_PORT = int(os.environ.get("VOICE_PORT", "7006"))
PUBLIC_IP_OVERRIDE = os.environ.get("RELAY_IP", "").strip()

SA_COUNTRIES = {"BR", "AR", "CL", "UY", "PY", "BO", "PE", "EC", "CO", "VE"}


def detect_public_ip() -> str:
    if PUBLIC_IP_OVERRIDE:
        return PUBLIC_IP_OVERRIDE
    for url in ("https://api.ipify.org", "https://ifconfig.me/ip"):
        try:
            with urllib.request.urlopen(url, timeout=2.0) as resp:
                ip = resp.read().decode("utf-8").strip()
                if ip:
                    return ip
        except Exception:
            pass
    return "127.0.0.1"


def is_same_subnet(ip1: str, ip2: str) -> bool:
    if not ip1 or not ip2:
        return False
    p1 = ip1.split(".")
    p2 = ip2.split(".")
    return len(p1) == 4 and len(p2) == 4 and p1[:3] == p2[:3]


class ClientSession:
    def __init__(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter, client_id: str, ip: str):
        self.reader = reader
        self.writer = writer
        self.client_id = client_id
        self.ip = ip
        self.lan_ip = ip
        self.lan_port = 7000
        self.stun_ip: Optional[str] = None
        self.stun_port: Optional[int] = None

        self.name = "Player"
        self.room = "rollback-main"
        self.channel = ""
        self.status = "AVAILABLE"
        self.country = ""
        self.avatar = 0
        self.ping_ms = 0

        self.opponent_id: Optional[str] = None
        self.match_game = ""
        self.match_emulator = "bsnes"
        self.match_format = 2
        self.is_match_p1 = False
        self.hosting_game = ""
        self.hosting_emulator = "bsnes"
        self.hosting_delay = 0
        self.hosting_mode = "P2P"
        self.hosting_rom_hash = ""

        self.room_partner_id = ""
        self.room_host_id = ""
        self.room_game = ""
        self.room_emulator = "bsnes"
        self.room_delay = 0
        self.room_mode = "P2P"
        self.koth_room_id = ""
        self.spectating_p1 = ""

        self.is_relay_node = False

    async def send(self, payload: dict) -> bool:
        try:
            data = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
            self.writer.write(data)
            await self.writer.drain()
            return True
        except Exception:
            return False


class UDPRelayProtocol(asyncio.DatagramProtocol):
    def __init__(self, server: "RollbackLobbyServer"):
        self.server = server
        self.transport = None

    def connection_made(self, transport):
        self.transport = transport
        sock = transport.get_extra_info("socket")
        if sock:
            try:
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 * 1024 * 1024)
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 4 * 1024 * 1024)
            except Exception:
                pass
        logger.info(f"UDP STUN/Relay listening on 0.0.0.0:{UDP_PORT}")

    def datagram_received(self, data: bytes, addr: Tuple[str, int]):
        # 1. STUN discovery
        if data.startswith(b"STUN_PROBE:"):
            try:
                parts = data.decode("utf-8", errors="ignore").split(":")
                cid = parts[1].strip() if len(parts) >= 2 else ""
                lan_port = int(parts[2]) if len(parts) >= 3 and parts[2].strip().isdigit() else 0
                ts_part = parts[3].strip() if len(parts) >= 4 else ""
                sess = self.server.clients.get(cid)
                if sess:
                    changed = (sess.stun_ip != addr[0] or sess.stun_port != addr[1] or (lan_port > 0 and sess.lan_port != lan_port))
                    sess.stun_ip = addr[0]
                    sess.stun_port = addr[1]
                    if lan_port > 0:
                        sess.lan_port = lan_port
                    if changed:
                        logger.info(f"STUN: {sess.name} ({cid}) -> {addr[0]}:{addr[1]} (lan_port={sess.lan_port})")
                        asyncio.create_task(self.server.broadcast_player_list(sess.room))
                    asyncio.create_task(sess.send({
                        "type": "STUN_ACK",
                        "stun_ip": addr[0],
                        "stun_port": addr[1],
                    }))
                    pong = f"STUN_PONG:{ts_part}".encode("utf-8") if ts_part else b"STUN_PONG"
                    self.transport.sendto(pong, addr)
            except Exception as e:
                logger.error(f"STUN_PROBE error: {e}")
            return

        is_punch = data.startswith(b"ROLLBACK_PUNCH") or data.startswith(b"RELAY_PUNCH")
        now_ts = time.time()

        # 2. Fast-path known relay endpoint
        mapping = self.server.endpoint_to_match.get(addr)
        if mapping:
            match, role = mapping
            target_key = "p2_addr" if role == "p1" else "p1_addr"
            match[f"{role}_last_recv"] = now_ts
            match["last_activity"] = now_ts
            if not is_punch:
                target = match.get(target_key)
                if target:
                    self.transport.sendto(data, target)
            return

        # 3. Bind new/migrated endpoint to active relay match
        for m in list(self.server.active_matches):
            is_p1 = False
            is_p2 = False
            if m.get("p1_stun_addr") and addr == m["p1_stun_addr"]:
                is_p1 = True
            elif m.get("p2_stun_addr") and addr == m["p2_stun_addr"]:
                is_p2 = True
            elif m["p1_ip"] != "0.0.0.0" and m["p2_ip"] != "0.0.0.0" and m["p1_ip"] != m["p2_ip"]:
                if addr[0] == m["p1_ip"]:
                    is_p1 = True
                elif addr[0] == m["p2_ip"]:
                    is_p2 = True
            elif data.startswith(b"RELAY_PUNCH:"):
                slot = data.decode("utf-8", errors="ignore").split(":", 1)[1].strip()
                if slot == "1":
                    is_p1 = True
                elif slot == "2":
                    is_p2 = True
            elif not m.get("p1_addr") and (m["p1_ip"] == "0.0.0.0" or addr[0] == m["p1_ip"]):
                is_p1 = True
            elif not m.get("p2_addr") and (m["p2_ip"] == "0.0.0.0" or addr[0] == m["p2_ip"]):
                is_p2 = True
            elif m.get("p1_addr") and m.get("p2_addr") and addr[0] in (m["p1_ip"], m["p2_ip"]):
                p1_idle = now_ts - m.get("p1_last_recv", 0)
                p2_idle = now_ts - m.get("p2_last_recv", 0)
                if p2_idle > p1_idle:
                    is_p2 = True
                else:
                    is_p1 = True

            if is_p1:
                old = m.get("p1_addr")
                if old and old in self.server.endpoint_to_match:
                    del self.server.endpoint_to_match[old]
                m["p1_addr"] = addr
                self.server.endpoint_to_match[addr] = (m, "p1")
                m["p1_last_recv"] = now_ts
                m["last_activity"] = now_ts
                logger.info(f"UDP Relay: Bound P1 {m['p1_name']} -> {addr}")
                if not is_punch and m.get("p2_addr"):
                    self.transport.sendto(data, m["p2_addr"])
                return
            if is_p2:
                old = m.get("p2_addr")
                if old and old in self.server.endpoint_to_match:
                    del self.server.endpoint_to_match[old]
                m["p2_addr"] = addr
                self.server.endpoint_to_match[addr] = (m, "p2")
                m["p2_last_recv"] = now_ts
                m["last_activity"] = now_ts
                logger.info(f"UDP Relay: Bound P2 {m['p2_name']} -> {addr}")
                if not is_punch and m.get("p1_addr"):
                    self.transport.sendto(data, m["p1_addr"])
                return


class RollbackLobbyServer:
    def __init__(self):
        self.clients: Dict[str, ClientSession] = {}
        self.rooms: Dict[str, Set[str]] = {}
        self.relays: Dict[str, dict] = {}
        self.live_streams: Dict[str, dict] = {}
        self.koth_rooms: Dict[str, dict] = {}
        self.channel_history: Dict[str, List[dict]] = {}
        self.speedruns_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "speedruns.json")
        self.speedruns: List[dict] = self._load_speedruns()
        self.active_matches: List[dict] = []
        self.endpoint_to_match: Dict[Tuple[str, int], Tuple[dict, str]] = {}
        self.public_ip = detect_public_ip()
        self._next_id = 1
        self._next_koth_id = 1
        self._next_match_id = 1
        self._fast_relay = None
        self._load_fast_relay()

    def _load_speedruns(self) -> List[dict]:
        try:
            if os.path.isfile(self.speedruns_path):
                with open(self.speedruns_path, "r", encoding="utf-8") as f:
                    data = json.load(f)
                if isinstance(data, list):
                    return data
        except Exception as e:
            logger.warning(f"Failed to load speedruns.json: {e}")
        return []

    def _save_speedruns(self):
        try:
            tmp = self.speedruns_path + ".tmp"
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump(self.speedruns, f, separators=(",", ":"))
            os.replace(tmp, self.speedruns_path)
        except Exception as e:
            logger.warning(f"Failed to save speedruns.json: {e}")

    def _speedrun_board_payload(self) -> dict:
        ordered = sorted(
            self.speedruns,
            key=lambda e: (int(e.get("time_ms", 0)), str(e.get("recorded_at", "")))
        )[:500]
        return {"type": "SPEEDRUN_BOARD", "entries": ordered}

    async def broadcast_speedrun_board(self, room: str):
        await self.broadcast_room(room, self._speedrun_board_payload())

    def _load_fast_relay(self):
        so_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "relay_fast.so")
        if not os.path.isfile(so_path):
            return
        try:
            lib = ctypes.CDLL(so_path)
            lib.relay_start.argtypes = [ctypes.c_uint16]
            lib.relay_start.restype = ctypes.c_int
            lib.relay_add_1v1.argtypes = [ctypes.c_uint32, ctypes.c_char_p, ctypes.c_char_p]
            lib.relay_add_1v1.restype = ctypes.c_int
            lib.relay_remove_1v1.argtypes = [ctypes.c_uint32]
            lib.relay_remove_1v1.restype = None
            lib.relay_is_idle.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
            lib.relay_is_idle.restype = ctypes.c_int
            lib.relay_pop_stun_event.argtypes = [
                ctypes.c_char_p, ctypes.c_int,
                ctypes.c_char_p, ctypes.c_int,
                ctypes.POINTER(ctypes.c_int),
            ]
            lib.relay_pop_stun_event.restype = ctypes.c_int
            if hasattr(lib, "relay_pop_stun_event_ex"):
                lib.relay_pop_stun_event_ex.argtypes = [
                    ctypes.c_char_p, ctypes.c_int,
                    ctypes.c_char_p, ctypes.c_int,
                    ctypes.POINTER(ctypes.c_int),
                    ctypes.POINTER(ctypes.c_int),
                ]
                lib.relay_pop_stun_event_ex.restype = ctypes.c_int
            if lib.relay_start(UDP_PORT) == 0:
                self._fast_relay = lib
                logger.info(f"C epoll fast-relay active on UDP 0.0.0.0:{UDP_PORT} (relay_fast.so)")
        except Exception as e:
            logger.warning(f"Failed to load relay_fast.so, using Python asyncio UDP: {e}")
            self._fast_relay = None

    async def resolve_country(self, session: ClientSession, ip: str):
        if ip.startswith(("127.", "10.", "192.168.", "172.16.", "172.17.")):
            session.country = "BR"
            return
        try:
            def _fetch():
                with urllib.request.urlopen(f"http://ip-api.com/json/{ip}?fields=countryCode", timeout=2.0) as r:
                    return json.loads(r.read().decode("utf-8")).get("countryCode", "")
            code = await asyncio.to_thread(_fetch)
            if code:
                session.country = code
                await self.broadcast_player_list(session.room)
        except Exception:
            session.country = session.country or "US"

    async def broadcast_room(self, room: str, payload: dict):
        for cid in list(self.rooms.get(room, ())):
            sess = self.clients.get(cid)
            if sess and not sess.is_relay_node:
                await sess.send(payload)

    async def broadcast_player_list(self, room: str):
        players = []
        for cid in list(self.rooms.get(room, ())):
            s = self.clients.get(cid)
            if s and not s.is_relay_node:
                players.append({
                    "id": s.client_id,
                    "name": s.name,
                    "status": s.status,
                    "country": s.country or "US",
                    "avatar": s.avatar,
                    "ping": s.ping_ms,
                    "p2p_ip": s.stun_ip or s.ip,
                    "p2p_port": s.stun_port or 7000,
                    "lan_ip": s.lan_ip or s.ip,
                    "lan_port": s.lan_port if s.lan_port > 0 else 7000,
                    "channel": s.channel,
                })
        await self.broadcast_room(room, {"type": "PLAYERS", "players": players})

    async def broadcast_open_hosts(self, room: str):
        hosts = []
        for cid in list(self.rooms.get(room, ())):
            s = self.clients.get(cid)
            if s and not s.is_relay_node and s.hosting_game:
                hosts.append({
                    "host_id": s.client_id,
                    "host_name": s.name,
                    "emulator": s.hosting_emulator,
                    "game": s.hosting_game,
                    "delay": s.hosting_delay,
                    "rom_hash": s.hosting_rom_hash,
                })
        await self.broadcast_room(room, {"type": "OPEN_HOSTS", "hosts": hosts})

    async def broadcast_live_matches(self, room: str):
        now_ts = time.time()
        matches = []
        for cid in list(self.rooms.get(room, ())):
            s = self.clients.get(cid)
            if s and not s.is_relay_node and s.status == "PLAYING" and s.is_match_p1 and s.opponent_id:
                opp = self.clients.get(s.opponent_id)
                if opp:
                    spec_count = 0
                    st = self.live_streams.get(s.name.lower())
                    if st:
                        specs = st.setdefault("spectators", {})
                        for k in [k for k, ts in specs.items() if (now_ts - ts) > 8.0]:
                            del specs[k]
                        spec_count = len(specs)
                        st["last_broadcast_spec"] = spec_count
                    matches.append({
                        "id": f"{s.client_id}_{opp.client_id}",
                        "p1_name": s.name,
                        "p2_name": opp.name,
                        "p1_country": s.country or "US",
                        "p2_country": opp.country or "US",
                        "emulator": s.match_emulator,
                        "game": s.match_game,
                        "format": f"FT{s.match_format}" if s.match_format in (2, 3) else "Free",
                        "spectators": spec_count,
                    })
        await self.broadcast_room(room, {"type": "LIVE_MATCHES", "matches": matches})

    async def notify_spectator_count_if_changed(self, p1_key: str, st: dict):
        cur_cnt = len(st.get("spectators", {}))
        if cur_cnt == st.get("last_broadcast_spec", 0):
            return
        st["last_broadcast_spec"] = cur_cnt
        rooms_to_notify = set()
        for s in list(self.clients.values()):
            if not s.is_relay_node and s.status == "PLAYING" and s.is_match_p1 and s.name.lower() == p1_key:
                rooms_to_notify.add(s.room)
        for r in rooms_to_notify:
            await self.broadcast_live_matches(r)

    def remove_matches_for_client(self, client_id: str):
        kept = []
        for m in self.active_matches:
            if m.get("p1_id") == client_id or m.get("p2_id") == client_id:
                if self._fast_relay and m.get("fast_id"):
                    self._fast_relay.relay_remove_1v1(m["fast_id"])
                for k in ("p1_addr", "p2_addr"):
                    ep = m.get(k)
                    if ep and ep in self.endpoint_to_match:
                        del self.endpoint_to_match[ep]
            else:
                kept.append(m)
        self.active_matches = kept

    async def leave_match_room(self, session: ClientSession, reason_suffix: str = "left the match room."):
        was_host = (session.room_host_id == session.client_id) or bool(session.hosting_game)
        session.hosting_game = ""
        session.status = "AVAILABLE"
        partner = self.clients.get(session.room_partner_id)
        session.room_partner_id = ""
        session.room_host_id = ""
        if partner:
            partner.room_partner_id = ""
            if was_host:
                partner.room_host_id = ""
                partner.status = "AVAILABLE"
                await partner.send({"type": "ROOM_CLOSED", "reason": f"{session.name} {reason_suffix}"})
            else:
                partner.hosting_game = partner.room_game
                partner.hosting_emulator = partner.room_emulator
                partner.hosting_delay = partner.room_delay
                partner.hosting_mode = partner.room_mode
                partner.status = "AWAY"
                await partner.send({
                    "type": "ROOM_JOINED",
                    "host_id": partner.client_id,
                    "host_name": partner.name,
                    "guest_id": "",
                    "guest_name": "",
                    "game": partner.room_game,
                    "mode": partner.room_mode,
                    "delay": partner.room_delay,
                })
                await partner.send({"type": "ROOM_CHAT", "sender": "System", "text": f"{session.name} {reason_suffix}"})
        await self.broadcast_open_hosts(session.room)
        await self.broadcast_player_list(session.room)

    async def broadcast_koth_rooms(self, lobby_room: str):
        items = []
        for kid, kr in self.koth_rooms.items():
            if kr["lobby_room"] != lobby_room:
                continue
            valid_q = [cid for cid in kr["queue"] if cid in self.clients]
            kr["queue"] = valid_q
            if not valid_q:
                continue
            host_s = self.clients.get(kr["host_id"])
            king_s = self.clients.get(valid_q[0])
            items.append({
                "id": kid,
                "host_id": kr["host_id"],
                "host_name": host_s.name if host_s else (king_s.name if king_s else "?"),
                "game": kr["game"],
                "emulator": kr["emulator"],
                "mode": kr["mode"],
                "delay": kr["delay"],
                "max_players": kr["max_players"],
                "count": len(valid_q),
                "king_name": king_s.name if king_s else "",
                "win_streak": kr["win_streak"],
                "in_match": kr["in_match"],
                "rom_hash": kr["rom_hash"],
            })
        await self.broadcast_room(lobby_room, {"type": "KOTH_ROOMS", "rooms": items})

    async def broadcast_koth_state(self, kr: dict):
        valid_q = [cid for cid in kr["queue"] if cid in self.clients]
        kr["queue"] = valid_q
        members = []
        for cid in valid_q:
            s = self.clients[cid]
            members.append({
                "id": s.client_id,
                "name": s.name,
                "country": s.country,
                "avatar": s.avatar,
                "ping_ms": s.ping_ms,
                "status": s.status,
            })
        p1_rep = kr["reports"].get(valid_q[0], "") if len(valid_q) >= 1 else ""
        p2_rep = kr["reports"].get(valid_q[1], "") if len(valid_q) >= 2 else ""
        payload = {
            "type": "KOTH_STATE",
            "active": True,
            "id": kr["id"],
            "host_id": kr["host_id"],
            "game": kr["game"],
            "emulator": kr["emulator"],
            "mode": kr["mode"],
            "delay": kr["delay"],
            "max_players": kr["max_players"],
            "rom_hash": kr["rom_hash"],
            "win_streak": kr["win_streak"],
            "in_match": kr["in_match"],
            "p1_report": p1_rep,
            "p2_report": p2_rep,
            "members": members,
        }
        for cid in valid_q:
            s = self.clients.get(cid)
            if s:
                await s.send(payload)

    async def broadcast_koth_chat(self, kr: dict, sender: str, text: str, is_system: bool = False):
        payload = {
            "type": "KOTH_CHAT",
            "sender": sender,
            "text": text,
            "is_system": is_system,
        }
        for cid in list(kr["queue"]):
            s = self.clients.get(cid)
            if s:
                await s.send(payload)

    async def apply_koth_result(self, kr: dict, winner: str, reason: str):
        valid_q = [cid for cid in kr["queue"] if cid in self.clients]
        kr["queue"] = valid_q
        if len(valid_q) < 2:
            kr["in_match"] = False
            kr["reports"].clear()
            await self.broadcast_koth_state(kr)
            await self.broadcast_koth_rooms(kr["lobby_room"])
            return
        p1_id, p2_id = valid_q[0], valid_q[1]
        p1 = self.clients.get(p1_id)
        p2 = self.clients.get(p2_id)
        if winner == "P1":
            kr["win_streak"] = int(kr.get("win_streak", 0)) + 1
            kr["queue"].append(kr["queue"].pop(1))  # loser (P2) goes to back
            msg = f"{reason}: {p1.name if p1 else 'P1'} stays King ({kr['win_streak']} streak)! {p2.name if p2 else 'P2'} moved to back of queue."
        else:
            kr["win_streak"] = 1
            kr["queue"].append(kr["queue"].pop(0))  # loser (P1) goes to back; P2 becomes new King
            msg = f"{reason}: {p2.name if p2 else 'P2'} is the new King! {p1.name if p1 else 'P1'} moved to back of queue."
        kr["in_match"] = False
        kr["reports"].clear()
        await self.broadcast_koth_state(kr)
        await self.broadcast_koth_rooms(kr["lobby_room"])
        await self.broadcast_koth_chat(kr, "System", msg, True)

    async def leave_koth_room(self, session: ClientSession, reason_suffix: str = "left the KOTH room."):
        kid = session.koth_room_id
        if not kid:
            return
        session.koth_room_id = ""
        await session.send({"type": "KOTH_STATE", "active": False})
        kr = self.koth_rooms.get(kid)
        if not kr:
            return
        if session.client_id in kr["queue"]:
            was_front = (kr["queue"][0] == session.client_id)
            kr["queue"].remove(session.client_id)
            if was_front:
                kr["win_streak"] = 0
                kr["in_match"] = False
                kr["reports"].clear()
            elif len(kr["queue"]) < 2:
                kr["in_match"] = False
                kr["reports"].clear()
        kr["reports"].pop(session.client_id, None)
        kr["queue"] = [cid for cid in kr["queue"] if cid in self.clients]
        if not kr["queue"]:
            self.koth_rooms.pop(kid, None)
        else:
            if kr["host_id"] == session.client_id:
                kr["host_id"] = kr["queue"][0]
            await self.broadcast_koth_state(kr)
            await self.broadcast_koth_chat(kr, "System", f"{session.name} {reason_suffix}", True)
        await self.broadcast_koth_rooms(kr["lobby_room"])

    async def start_match_pair(
        self,
        host_sess: ClientSession,
        join_sess: ClientSession,
        emulator: str,
        game: str,
        delay: int,
        match_format: int,
        mode: str,
    ):
        if host_sess.room_partner_id and host_sess.room_partner_id != join_sess.client_id:
            await self.leave_match_room(host_sess, "started another match.")
        if join_sess.room_partner_id and join_sess.room_partner_id != host_sess.client_id:
            await self.leave_match_room(join_sess, "started another match.")
        host_sess.hosting_game = ""
        host_sess.room_partner_id = ""
        join_sess.room_partner_id = ""
        host_sess.room_host_id = ""
        join_sess.room_host_id = ""
        host_sess.status = "PLAYING"
        join_sess.status = "PLAYING"
        host_sess.opponent_id = join_sess.client_id
        join_sess.opponent_id = host_sess.client_id
        host_sess.is_match_p1 = True
        join_sess.is_match_p1 = False
        host_sess.match_game = game
        join_sess.match_game = game
        host_sess.match_emulator = emulator
        join_sess.match_emulator = emulator
        host_sess.match_format = match_format
        join_sess.match_format = match_format

        p1_pub = host_sess.stun_ip or host_sess.ip
        p2_pub = join_sess.stun_ip or join_sess.ip
        same_pub = (p1_pub == p2_pub)

        host_local_port = 7000
        join_local_port = 7000

        if mode == "P2P" and same_pub:
            if host_sess.lan_ip == join_sess.lan_ip:
                host_target_ip, join_target_ip = "127.0.0.1", "127.0.0.1"
                host_local_port, host_remote_port = 7000, 7002
                join_local_port, join_remote_port = 7002, 7000
                active_mode = "LAN"
            else:
                host_target_ip, join_target_ip = join_sess.lan_ip, host_sess.lan_ip
                host_remote_port, join_remote_port = 7000, 7000
                active_mode = "LAN"
        elif mode == "P2P":
            host_target_ip = join_sess.stun_ip or join_sess.ip
            host_remote_port = join_sess.stun_port or 7000
            join_target_ip = host_sess.stun_ip or host_sess.ip
            join_remote_port = host_sess.stun_port or 7000
            active_mode = "P2P"
            # Pre-register a standby relay slot so both peers can transparently
            # fall back to the C epoll relay (UDP 7005) if direct P2P is blocked by NAT/CGNAT.
            standby_match = {
                "p1_id": host_sess.client_id,
                "p1_name": host_sess.name,
                "p1_ip": p1_pub,
                "p1_stun_addr": (host_sess.stun_ip, host_sess.stun_port) if host_sess.stun_ip else None,
                "p2_id": join_sess.client_id,
                "p2_name": join_sess.name,
                "p2_ip": p2_pub,
                "p2_stun_addr": (join_sess.stun_ip, join_sess.stun_port) if join_sess.stun_ip else None,
                "p1_addr": None,
                "p2_addr": None,
                "last_activity": time.time(),
            }
            self._next_match_id += 1
            standby_match["fast_id"] = self._next_match_id
            if self._fast_relay:
                self._fast_relay.relay_add_1v1(
                    standby_match["fast_id"],
                    p1_pub.encode("utf-8"),
                    p2_pub.encode("utf-8"),
                )
            self.active_matches.append(standby_match)
        else:
            if same_pub and host_sess.lan_ip == join_sess.lan_ip:
                host_local_port = 7000
                join_local_port = 7002
            relay_ip = self.public_ip
            relay_port = UDP_PORT
            relay_match = {
                "p1_id": host_sess.client_id,
                "p1_name": host_sess.name,
                "p1_ip": p1_pub,
                "p1_stun_addr": (host_sess.stun_ip, host_sess.stun_port) if host_sess.stun_ip else None,
                "p2_id": join_sess.client_id,
                "p2_name": join_sess.name,
                "p2_ip": p2_pub,
                "p2_stun_addr": (join_sess.stun_ip, join_sess.stun_port) if join_sess.stun_ip else None,
                "p1_addr": None,
                "p2_addr": None,
                "last_activity": time.time(),
            }
            both_sa = (host_sess.country in SA_COUNTRIES) and (join_sess.country in SA_COUNTRIES)
            br_relay = self.relays.get("BR")
            dispatched_br = False
            if both_sa and br_relay:
                dispatched_br = await br_relay["session"].send({"type": "NEW_RELAY_MATCH", "match": {
                    "p1_id": host_sess.client_id,
                    "p1_name": host_sess.name,
                    "p1_ip": p1_pub,
                    "p2_id": join_sess.client_id,
                    "p2_name": join_sess.name,
                    "p2_ip": p2_pub,
                }})
                if dispatched_br:
                    relay_ip = br_relay["ip"]
                    relay_port = br_relay["port"]
                    logger.info(f"MATCH_START [RELAY BR]: {host_sess.name} <-> {join_sess.name} via {relay_ip}:{relay_port}")
                else:
                    logger.warning("BR relay TCP connection lost; falling back to US relay.")
                    self.relays.pop("BR", None)
            if not dispatched_br:
                self._next_match_id += 1
                relay_match["fast_id"] = self._next_match_id
                if self._fast_relay:
                    self._fast_relay.relay_add_1v1(
                        relay_match["fast_id"],
                        p1_pub.encode("utf-8"),
                        p2_pub.encode("utf-8"),
                    )
                self.active_matches.append(relay_match)
                logger.info(f"MATCH_START [RELAY]: {host_sess.name} <-> {join_sess.name} via {relay_ip}:{relay_port}")

            host_target_ip = relay_ip
            join_target_ip = relay_ip
            host_remote_port = relay_port
            join_remote_port = relay_port
            active_mode = "RELAY"

        await host_sess.send({
            "type": "MATCH_START",
            "role": "HOST",
            "mode": active_mode,
            "opponent_id": join_sess.client_id,
            "opponent_name": join_sess.name,
            "opponent_ip": host_target_ip,
            "local_port": host_local_port,
            "remote_port": host_remote_port,
            "delay": delay,
            "format": match_format,
            "emulator": emulator,
            "game": game,
        })
        await join_sess.send({
            "type": "MATCH_START",
            "role": "JOIN",
            "mode": active_mode,
            "opponent_id": host_sess.client_id,
            "opponent_name": host_sess.name,
            "opponent_ip": join_target_ip,
            "local_port": join_local_port,
            "remote_port": join_remote_port,
            "delay": delay,
            "format": match_format,
            "emulator": emulator,
            "game": game,
        })
        await self.broadcast_open_hosts(host_sess.room)
        await self.broadcast_live_matches(host_sess.room)
        await self.broadcast_player_list(host_sess.room)

    def make_unique_name(self, room: str, desired: str, exclude_cid: str = "") -> str:
        base = (desired or "Player").strip()[:16] or "Player"
        taken = set()
        for cid in self.rooms.get(room, ()):
            if cid == exclude_cid:
                continue
            es = self.clients.get(cid)
            if es and not es.is_relay_node and es.name:
                taken.add(es.name.lower())
        if base.lower() not in taken:
            return base
        idx = 2
        while True:
            suffix = f"_{idx}"
            candidate = f"{base[:max(1, 16 - len(suffix))]}{suffix}"
            if candidate.lower() not in taken:
                return candidate
            idx += 1

    async def handle_message(self, session: ClientSession, msg: dict):
        mtype = msg.get("type", "")

        if mtype == "PING":
            if "ts" in msg:
                await session.send({"type": "PONG", "ts": msg["ts"]})
            return

        if mtype == "PING_REPORT":
            try:
                reported = max(1, min(999, int(msg.get("ping", 0))))
            except (TypeError, ValueError):
                return
            if reported > 0 and (session.ping_ms == 0 or abs(reported - session.ping_ms) >= 2):
                session.ping_ms = reported
                await self.broadcast_player_list(session.room)
            return

        if mtype == "LOGIN":
            desired_name = str(msg.get("name", "Player")).strip()[:16] or "Player"
            session.room = str(msg.get("room", "rollback-main"))
            session.name = self.make_unique_name(session.room, desired_name, session.client_id)
            session.status = str(msg.get("status", "AVAILABLE"))
            session.lan_ip = str(msg.get("lan_ip", session.ip))
            session.avatar = int(msg.get("avatar", 0))
            session.country = ""
            if session.ip.startswith(("127.", "10.", "192.168.", "172.16.", "172.17.")):
                session.country = str(msg.get("country", "BR")) or "BR"
            else:
                asyncio.create_task(self.resolve_country(session, session.ip))

            self.rooms.setdefault(session.room, set()).add(session.client_id)
            await session.send({
                "type": "WELCOME",
                "id": session.client_id,
                "name": session.name,
                "room": session.room,
                "ip": session.ip,
                "udp_port": UDP_PORT,
            })
            await self.broadcast_player_list(session.room)
            await self.broadcast_open_hosts(session.room)
            await self.broadcast_live_matches(session.room)
            await self.broadcast_koth_rooms(session.room)
            await session.send(self._speedrun_board_payload())

        elif mtype == "STATUS":
            if not (session.hosting_game or session.room_partner_id or session.status == "PLAYING"):
                session.status = str(msg.get("status", "AVAILABLE"))
            await self.broadcast_player_list(session.room)

        elif mtype == "AVATAR":
            session.avatar = int(msg.get("avatar", 0))
            await self.broadcast_player_list(session.room)

        elif mtype == "PROFILE_UPDATE":
            new_name = str(msg.get("name", "")).strip()[:16]
            if new_name:
                unique_name = self.make_unique_name(session.room, new_name, session.client_id)
                session.name = unique_name
                if unique_name != new_name:
                    await session.send({"type": "NAME_ASSIGNED", "name": unique_name})
            if "status" in msg and not (session.hosting_game or session.room_partner_id or session.status == "PLAYING"):
                session.status = str(msg.get("status", "AVAILABLE"))
            if "avatar" in msg:
                session.avatar = int(msg.get("avatar", 0))
            await self.broadcast_player_list(session.room)
            await self.broadcast_open_hosts(session.room)
            await self.broadcast_live_matches(session.room)
            await self.broadcast_koth_rooms(session.room)

        elif mtype == "CHANNEL_JOIN":
            ch = str(msg.get("channel", "")).strip()[:128]
            session.channel = ch
            if ch:
                hist = self.channel_history.get(ch.lower(), [])
                if hist:
                    await session.send({"type": "CHANNEL_HISTORY", "channel": ch, "messages": hist})
            await self.broadcast_player_list(session.room)

        elif mtype == "CHAT":
            text = str(msg.get("text", "")).strip()
            channel = str(msg.get("channel", "")).strip()[:128]
            if text:
                payload = {"type": "CHAT", "sender": session.name, "text": text}
                if channel:
                    payload["channel"] = channel
                    hist = self.channel_history.setdefault(channel.lower(), [])
                    hist.append({"sender": session.name, "text": text, "ts": time.strftime("%H:%M")})
                    if len(hist) > 50:
                        del hist[:-50]
                await self.broadcast_room(session.room, payload)

        elif mtype == "CHALLENGE_REQ":
            target = self.clients.get(str(msg.get("target_id", "")))
            if not target:
                return
            if session.status == "PLAYING" or target.status != "AVAILABLE" or session.hosting_game or session.room_partner_id or target.hosting_game or target.room_partner_id:
                await session.send({
                    "type": "CHALLENGE_REJECTED",
                    "from_name": target.name,
                    "reason": f"{target.name} is currently unavailable.",
                })
                return
            await target.send({
                "type": "CHALLENGE_INCOMING",
                "from_id": session.client_id,
                "from_name": session.name,
                "emulator": msg.get("emulator", "bsnes"),
                "game": msg.get("game", ""),
                "format": int(msg.get("format", 2)),
                "delay": int(msg.get("delay", 2)),
                "mode": msg.get("mode", "P2P"),
                "rom_hash": str(msg.get("rom_hash", "")),
            })

        elif mtype == "CHALLENGE_RESP":
            challenger = self.clients.get(str(msg.get("from_id", "")))
            if not challenger:
                return
            if msg.get("accept", False):
                if session.status != "AVAILABLE" or challenger.status == "PLAYING" or session.hosting_game or session.room_partner_id or challenger.hosting_game or challenger.room_partner_id:
                    await session.send({"type": "CHALLENGE_REJECTED", "from_name": challenger.name, "reason": "Player is no longer available."})
                    await challenger.send({"type": "CHALLENGE_REJECTED", "from_name": session.name, "reason": "Player is no longer available."})
                    return
                await self.start_match_pair(
                    challenger,
                    session,
                    str(msg.get("emulator", "bsnes")),
                    str(msg.get("game", "")),
                    int(msg.get("delay", 2)),
                    int(msg.get("format", 2)),
                    str(msg.get("mode", "P2P")),
                )
            else:
                reason = str(msg.get("reason", "")).strip() or "Challenge declined."
                await challenger.send({
                    "type": "CHALLENGE_REJECTED",
                    "from_name": session.name,
                    "reason": reason,
                })

        elif mtype == "HOST_OPEN":
            session.hosting_emulator = str(msg.get("emulator", "bsnes"))
            session.hosting_game = str(msg.get("game", ""))
            session.hosting_delay = int(msg.get("delay", 2))
            session.hosting_mode = str(msg.get("mode", "P2P"))
            session.hosting_rom_hash = str(msg.get("rom_hash", ""))
            session.status = "AWAY"
            await self.broadcast_open_hosts(session.room)
            await self.broadcast_player_list(session.room)

        elif mtype == "HOST_CANCEL":
            session.hosting_game = ""
            if not session.room_partner_id:
                session.status = "AVAILABLE"
            await self.broadcast_open_hosts(session.room)
            await self.broadcast_player_list(session.room)

        elif mtype == "HOST_JOIN":
            if session.status == "PLAYING" or session.room_partner_id or session.hosting_game:
                await session.send({
                    "type": "CHAT",
                    "sender": "SYSTEM",
                    "text": "Cannot join host room while you are already in a room or match.",
                })
                return
            host = self.clients.get(str(msg.get("host_id", "")))
            if not host or not host.hosting_game or host.status == "PLAYING" or host.room_partner_id:
                await session.send({
                    "type": "CHAT",
                    "sender": "SYSTEM",
                    "text": "Could not join host room (room is no longer available).",
                })
                await self.broadcast_open_hosts(session.room)
                return
            host.status = "AWAY"
            session.status = "AWAY"
            host.room_partner_id = session.client_id
            session.room_partner_id = host.client_id
            host.room_host_id = host.client_id
            session.room_host_id = host.client_id
            host.room_game = host.hosting_game
            host.room_emulator = host.hosting_emulator
            host.room_delay = host.hosting_delay
            host.room_mode = host.hosting_mode
            host.hosting_game = ""
            payload = {
                "type": "ROOM_JOINED",
                "host_id": host.client_id,
                "host_name": host.name,
                "guest_id": session.client_id,
                "guest_name": session.name,
                "game": host.room_game,
                "mode": host.room_mode,
                "delay": host.room_delay,
            }
            await host.send(payload)
            await session.send(payload)
            await self.broadcast_open_hosts(session.room)
            await self.broadcast_player_list(session.room)

        elif mtype == "ROOM_CHAT":
            text = str(msg.get("text", "")).strip()
            if text:
                payload = {"type": "ROOM_CHAT", "sender": session.name, "text": text}
                await session.send(payload)
                partner = self.clients.get(session.room_partner_id)
                if partner:
                    await partner.send(payload)

        elif mtype == "ROOM_DELAY":
            try:
                delay_val = max(0, min(8, int(msg.get("delay", session.room_delay))))
            except Exception:
                delay_val = session.room_delay
            session.room_delay = delay_val
            session.hosting_delay = delay_val
            partner = self.clients.get(session.room_partner_id)
            if partner:
                partner.room_delay = delay_val
                await partner.send({"type": "ROOM_DELAY", "delay": delay_val})
            await self.broadcast_open_hosts(session.room)

        elif mtype == "ROOM_MODE":
            mode_val = str(msg.get("mode", session.room_mode)).upper()
            if mode_val not in ("P2P", "RELAY"):
                mode_val = session.room_mode
            session.room_mode = mode_val
            session.hosting_mode = mode_val
            partner = self.clients.get(session.room_partner_id)
            if partner:
                partner.room_mode = mode_val
                await partner.send({"type": "ROOM_MODE", "mode": mode_val})

        elif mtype == "ROOM_LEAVE":
            await self.leave_match_room(session, "left the match room.")

        elif mtype == "ROOM_START":
            if session.client_id != session.room_host_id:
                await session.send({"type": "CHAT", "sender": "SYSTEM", "text": "Only the room host can start the match."})
                return
            guest = self.clients.get(session.room_partner_id)
            if guest:
                delay_val = session.room_delay
                if "delay" in msg:
                    try:
                        delay_val = max(0, min(8, int(msg["delay"])))
                    except Exception:
                        pass
                await self.start_match_pair(
                    session,
                    guest,
                    session.room_emulator,
                    session.room_game,
                    delay_val,
                    2,
                    session.room_mode,
                )

        elif mtype == "SPECTATE_JOIN":
            session.spectating_p1 = str(msg.get("p1", "")).strip()

        elif mtype == "SPECTATE_LEAVE":
            session.spectating_p1 = ""

        elif mtype == "MATCH_CHAT":
            text = str(msg.get("text", "")).strip()
            if text:
                target_p1 = str(msg.get("p1", "")).strip() or session.spectating_p1
                if target_p1 and not session.opponent_id:
                    p1_lc = target_p1.lower()
                    p1_sess = None
                    for c in self.clients.values():
                        if not c.is_relay_node and c.name.lower() == p1_lc:
                            p1_sess = c
                            break
                    payload = {"type": "MATCH_CHAT", "sender": f"[SPEC] {session.name}", "text": text}
                    recipients = set()
                    if p1_sess:
                        recipients.add(p1_sess.client_id)
                        if p1_sess.opponent_id and p1_sess.opponent_id in self.clients:
                            recipients.add(p1_sess.opponent_id)
                    for c in self.clients.values():
                        if not c.is_relay_node and c.spectating_p1.lower() == p1_lc:
                            recipients.add(c.client_id)
                    recipients.add(session.client_id)
                    for rid in recipients:
                        rs = self.clients.get(rid)
                        if rs:
                            await rs.send(payload)
                else:
                    payload = {"type": "MATCH_CHAT", "sender": session.name, "text": text}
                    p1_name = session.name if session.is_match_p1 else ""
                    if not p1_name and session.opponent_id and session.opponent_id in self.clients:
                        opp = self.clients[session.opponent_id]
                        if opp.is_match_p1:
                            p1_name = opp.name
                    recipients = {session.client_id}
                    if session.opponent_id and session.opponent_id in self.clients:
                        recipients.add(session.opponent_id)
                    if p1_name and text != "__BSNES_APP_CLOSED__":
                        p1_lc = p1_name.lower()
                        for c in self.clients.values():
                            if not c.is_relay_node and c.spectating_p1.lower() == p1_lc:
                                recipients.add(c.client_id)
                    for rid in recipients:
                        rs = self.clients.get(rid)
                        if rs:
                            await rs.send(payload)

        elif mtype == "MATCH_FINISH":
            session.status = "AVAILABLE"
            opp_id = session.opponent_id
            session.opponent_id = None
            session.is_match_p1 = False
            self.remove_matches_for_client(session.client_id)
            if opp_id and opp_id in self.clients:
                opp = self.clients[opp_id]
                opp.status = "AVAILABLE"
                opp.opponent_id = None
                opp.is_match_p1 = False
            if session.koth_room_id and session.koth_room_id in self.koth_rooms:
                kr = self.koth_rooms[session.koth_room_id]
                if kr.get("in_match"):
                    kr["in_match"] = False
                    await self.broadcast_koth_state(kr)
                    await self.broadcast_koth_rooms(kr["lobby_room"])
                    await self.broadcast_koth_chat(kr, "System", "Match finished! P1/P2 report the winner to rotate the queue.", True)
            await self.broadcast_live_matches(session.room)
            await self.broadcast_player_list(session.room)

        elif mtype == "KOTH_CREATE":
            if session.koth_room_id:
                await self.leave_koth_room(session, "left to create a new KOTH room.")
            if session.room_partner_id or session.hosting_game:
                await self.leave_match_room(session, "moved to a KOTH room.")
            kid = f"k{self._next_koth_id}"
            self._next_koth_id += 1
            game = str(msg.get("game", "")).strip()[:120]
            if not game:
                return
            try:
                delay_val = max(0, min(7, int(msg.get("delay", 0))))
            except (TypeError, ValueError):
                delay_val = 0
            try:
                max_p = max(2, min(16, int(msg.get("max_players", 16))))
            except (TypeError, ValueError):
                max_p = 16
            mode_val = str(msg.get("mode", "P2P")).upper()
            if mode_val not in ("P2P", "RELAY"):
                mode_val = "P2P"
            kr = {
                "id": kid,
                "lobby_room": session.room,
                "host_id": session.client_id,
                "game": game,
                "emulator": str(msg.get("emulator", "bsnes")),
                "mode": mode_val,
                "delay": delay_val,
                "max_players": max_p,
                "rom_hash": str(msg.get("rom_hash", "")).strip().lower(),
                "queue": [session.client_id],
                "win_streak": 0,
                "in_match": False,
                "reports": {},
            }
            self.koth_rooms[kid] = kr
            session.koth_room_id = kid
            await self.broadcast_koth_state(kr)
            await self.broadcast_koth_rooms(session.room)
            await self.broadcast_koth_chat(kr, "System", f"{session.name} opened a King of the Hill room for {game}.", True)

        elif mtype == "KOTH_JOIN":
            kid = str(msg.get("room_id", "")).strip()
            kr = self.koth_rooms.get(kid)
            if not kr:
                await session.send({"type": "CHAT", "sender": "SYSTEM", "text": "KOTH room no longer exists."})
                return
            if session.koth_room_id == kid:
                await self.broadcast_koth_state(kr)
                return
            if len(kr["queue"]) >= kr["max_players"]:
                await session.send({"type": "CHAT", "sender": "SYSTEM", "text": "KOTH room is full."})
                return
            if session.koth_room_id:
                await self.leave_koth_room(session, "joined another KOTH room.")
            if session.room_partner_id or session.hosting_game:
                await self.leave_match_room(session, "joined a KOTH room.")
            kr["queue"].append(session.client_id)
            session.koth_room_id = kid
            await self.broadcast_koth_state(kr)
            await self.broadcast_koth_rooms(kr["lobby_room"])
            await self.broadcast_koth_chat(kr, "System", f"{session.name} joined the queue (#{len(kr['queue'])}).", True)

        elif mtype == "KOTH_LEAVE":
            await self.leave_koth_room(session, "left the KOTH room.")

        elif mtype == "KOTH_SKIP":
            kr = self.koth_rooms.get(session.koth_room_id)
            if kr and not kr["in_match"] and session.client_id in kr["queue"] and len(kr["queue"]) > 1:
                idx = kr["queue"].index(session.client_id)
                kr["queue"].append(kr["queue"].pop(idx))
                if idx == 0:
                    kr["win_streak"] = 0
                kr["reports"].clear()
                await self.broadcast_koth_state(kr)
                await self.broadcast_koth_rooms(kr["lobby_room"])
                await self.broadcast_koth_chat(kr, "System", f"{session.name} moved to the back of the queue.", True)

        elif mtype == "KOTH_CHAT":
            kr = self.koth_rooms.get(session.koth_room_id)
            text = str(msg.get("text", "")).strip()
            if kr and text:
                await self.broadcast_koth_chat(kr, session.name, text, False)

        elif mtype == "KOTH_START":
            kr = self.koth_rooms.get(session.koth_room_id)
            if not kr or kr["in_match"] or len(kr["queue"]) < 2:
                return
            if session.client_id not in (kr["host_id"], kr["queue"][0]):
                return
            p1 = self.clients.get(kr["queue"][0])
            p2 = self.clients.get(kr["queue"][1])
            if not p1 or not p2:
                return
            delay_val = kr["delay"]
            if "delay" in msg:
                try:
                    delay_val = max(0, min(7, int(msg["delay"])))
                    kr["delay"] = delay_val
                except (TypeError, ValueError):
                    pass
            kr["in_match"] = True
            kr["reports"].clear()
            await self.broadcast_koth_state(kr)
            await self.broadcast_koth_rooms(kr["lobby_room"])
            await self.broadcast_koth_chat(kr, "System", f"Starting match: {p1.name} (King) vs {p2.name}!", True)
            await self.start_match_pair(
                p1,
                p2,
                kr["emulator"],
                kr["game"],
                delay_val,
                2,
                kr["mode"],
            )

        elif mtype == "KOTH_REPORT":
            kr = self.koth_rooms.get(session.koth_room_id)
            if not kr or len(kr["queue"]) < 2:
                return
            winner = str(msg.get("winner", "")).upper()
            if winner not in ("P1", "P2"):
                return
            is_host = (session.client_id == kr["host_id"])
            is_override = bool(msg.get("override", False)) and is_host
            p1_id, p2_id = kr["queue"][0], kr["queue"][1]
            if not is_override and session.client_id not in (p1_id, p2_id):
                return
            if is_override:
                await self.apply_koth_result(kr, winner, f"Host {session.name} confirmed")
                return
            kr["reports"][session.client_id] = winner
            r1 = kr["reports"].get(p1_id)
            r2 = kr["reports"].get(p2_id)
            if r1 and r2:
                if r1 == r2:
                    await self.apply_koth_result(kr, r1, "Both players confirmed")
                else:
                    kr["reports"].clear()
                    await self.broadcast_koth_state(kr)
                    await self.broadcast_koth_chat(kr, "System", "Conflict in match report! Host can choose P1 Won or P2 Won.", True)
            else:
                await self.broadcast_koth_state(kr)
                await self.broadcast_koth_chat(kr, "System", f"{session.name} reported {winner} won. Waiting for opponent confirmation.", True)

        elif mtype == "SPEEDRUN_LIST":
            await session.send(self._speedrun_board_payload())

        elif mtype == "SPEEDRUN_SUBMIT":
            game = str(msg.get("game", "")).strip()[:120]
            category = str(msg.get("category", "Any%")).strip()[:40] or "Any%"
            notes = str(msg.get("notes", "")).strip()[:140]
            try:
                time_ms = int(msg.get("time_ms", 0))
            except (TypeError, ValueError):
                time_ms = 0
            if game and 0 < time_ms < 86400000:
                runner = session.name or "Player"
                country = (str(msg.get("country", "")).strip()[:4] or session.country or "BR").upper()
                recorded_at = time.strftime("%Y-%m-%d %H:%M")
                key = (runner.lower(), game.lower(), category.lower())
                existing = None
                for item in self.speedruns:
                    ikey = (
                        str(item.get("runner", "")).lower(),
                        str(item.get("game", "")).lower(),
                        str(item.get("category", "")).lower(),
                    )
                    if ikey == key:
                        existing = item
                        break
                changed = False
                if existing is None:
                    self.speedruns.append({
                        "id": str(msg.get("id", ""))[:40] or f"sr_{int(time.time() * 1000)}",
                        "game": game,
                        "category": category,
                        "runner": runner,
                        "country": country,
                        "time_ms": time_ms,
                        "recorded_at": recorded_at,
                        "notes": notes,
                    })
                    changed = True
                elif time_ms < int(existing.get("time_ms", time_ms + 1)):
                    existing["time_ms"] = time_ms
                    existing["country"] = country
                    existing["recorded_at"] = recorded_at
                    existing["notes"] = notes
                    changed = True
                if changed:
                    if len(self.speedruns) > 500:
                        self.speedruns.sort(key=lambda r: int(r.get("time_ms", 0)))
                        self.speedruns = self.speedruns[:500]
                    await asyncio.to_thread(self._save_speedruns)
                    await self.broadcast_speedrun_board(session.room)
            return

        elif mtype == "RELAY_REGISTER":
            session.is_relay_node = True
            region = str(msg.get("region", "BR"))
            self.relays[region] = {
                "ip": str(msg.get("public_ip", session.ip)),
                "port": int(msg.get("port", UDP_PORT)),
                "session": session,
            }
            logger.info(f"Registered Regional Relay [{region}] -> {self.relays[region]['ip']}:{self.relays[region]['port']}")

        elif mtype == "RELAY_PING":
            await session.send({"type": "RELAY_PONG"})

    async def handle_http_request(self, first_line: str, headers: dict, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> bool:
        import hashlib, os, glob
        parts = first_line.split()
        method = parts[0].upper() if parts else "GET"
        raw_target = parts[1] if len(parts) >= 2 else "/"
        if "?" in raw_target:
            path, qs_raw = raw_target.split("?", 1)
            qparams = urllib.parse.parse_qs(qs_raw)
        else:
            path = raw_target
            qparams = {}
        keep_alive = headers.get("connection", "").lower() == "keep-alive"
        updates_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "updates")
        manifest_path = os.path.join(updates_dir, "update_manifest.json")

        async def send_http(status: str, ctype: str, body: bytes):
            conn_hdr = "keep-alive" if keep_alive else "close"
            hdr = (
                f"HTTP/1.1 {status}\r\n"
                f"Content-Type: {ctype}\r\n"
                f"Content-Length: {len(body)}\r\n"
                f"Connection: {conn_hdr}\r\n\r\n"
            ).encode("utf-8")
            writer.write(hdr + body)
            await writer.drain()

        if method == "POST" and path == "/api/spectate/state":
            try:
                clen = int(headers.get("content-length", "0") or "0")
                frame = int(qparams.get("frame", ["0"])[0])
            except ValueError:
                await send_http("400 Bad Request", "text/plain", b"Invalid numeric parameter")
                return False
            if clen <= 0 or clen > 2097152:
                await send_http("400 Bad Request", "text/plain", b"Invalid size")
                return False
            body = await asyncio.wait_for(reader.readexactly(clen), timeout=10.0)
            p1 = qparams.get("p1", [""])[0].strip().lower()
            if not p1:
                await send_http("400 Bad Request", "text/plain", b"Missing p1")
                return keep_alive
            now_ts = time.time()
            st = self.live_streams.setdefault(p1, {
                "state_frame": 0, "state_blob": b"", "state_ts": 0.0,
                "inputs": [], "want_state": False, "last_update": now_ts, "spectators": {}
            })
            st["state_frame"] = frame
            st["state_blob"] = body
            st["state_ts"] = now_ts
            st["want_state"] = False
            st["last_update"] = now_ts
            st["inputs"] = [rec for rec in st.get("inputs", []) if rec[0] >= frame]
            specs = st["spectators"]
            for k in [k for k, ts in specs.items() if (now_ts - ts) > 8.0]:
                del specs[k]
            await send_http("200 OK", "application/json", json.dumps({"spectators": len(specs), "want_state": False}).encode("utf-8"))
            return keep_alive

        if method == "POST" and path == "/api/spectate/inputs":
            try:
                clen = int(headers.get("content-length", "0") or "0")
            except ValueError:
                await send_http("400 Bad Request", "text/plain", b"Invalid Content-Length")
                return False
            if clen < 0 or clen > 65536 or (clen % 8) != 0:
                await send_http("400 Bad Request", "text/plain", b"Invalid size")
                return False
            body = await asyncio.wait_for(reader.readexactly(clen), timeout=5.0) if clen > 0 else b""
            p1 = qparams.get("p1", [""])[0].strip().lower()
            if not p1:
                await send_http("400 Bad Request", "text/plain", b"Missing p1")
                return keep_alive
            now_ts = time.time()
            st = self.live_streams.setdefault(p1, {
                "state_frame": 0, "state_blob": b"", "state_ts": 0.0,
                "inputs": [], "want_state": True, "last_update": now_ts, "spectators": {}
            })
            inps = st.setdefault("inputs", [])
            last_f = inps[-1][0] if inps else -1
            for off in range(0, len(body), 8):
                f, b1, b2 = struct.unpack_from("<IHH", body, off)
                if f > last_f:
                    inps.append((f, b1, b2))
                    last_f = f
            if len(inps) > 3600:
                del inps[:-3600]
            st["last_update"] = now_ts
            specs = st["spectators"]
            for k in [k for k, ts in specs.items() if (now_ts - ts) > 8.0]:
                del specs[k]
            await self.notify_spectator_count_if_changed(p1, st)
            await send_http("200 OK", "application/json", json.dumps({
                "spectators": len(specs),
                "want_state": bool(st.get("want_state", False)),
            }).encode("utf-8"))
            return keep_alive

        if method == "GET" and path == "/api/spectate/status":
            p1 = qparams.get("p1", [""])[0].strip().lower()
            now_ts = time.time()
            st = self.live_streams.get(p1)
            cnt = 0
            want = False
            if st:
                specs = st["spectators"]
                for k in [k for k, ts in specs.items() if (now_ts - ts) > 8.0]:
                    del specs[k]
                await self.notify_spectator_count_if_changed(p1, st)
                cnt = len(specs)
                want = bool(st.get("want_state", False)) or (cnt > 0 and not st.get("state_blob"))
            await send_http("200 OK", "application/json", json.dumps({"spectators": cnt, "want_state": want}).encode("utf-8"))
            return keep_alive

        if method == "GET" and path == "/api/spectate/state":
            p1 = qparams.get("p1", [""])[0].strip().lower()
            viewer = qparams.get("viewer", ["anon"])[0].strip()[:32] or "anon"
            if not p1:
                await send_http("400 Bad Request", "text/plain", b"Missing p1")
                return keep_alive
            now_ts = time.time()
            st = self.live_streams.get(p1)
            if not st:
                await send_http("404 Not Found", "text/plain", b"Stream not found")
                return keep_alive
            specs = st["spectators"]
            specs[viewer] = now_ts
            for k in [k for k, ts in specs.items() if (now_ts - ts) > 8.0]:
                del specs[k]
            await self.notify_spectator_count_if_changed(p1, st)
            if not st.get("state_blob") or (now_ts - st.get("state_ts", 0.0)) > 1.5:
                st["want_state"] = True
                await send_http("404 Not Found", "text/plain", b"Waiting for state")
                return keep_alive
            if (now_ts - st.get("last_update", 0.0)) > 10.0:
                await send_http("404 Not Found", "text/plain", b"Stream ended")
                return keep_alive
            pkt = struct.pack("<I", int(st["state_frame"])) + st["state_blob"]
            await send_http("200 OK", "application/octet-stream", pkt)
            return keep_alive

        if method == "GET" and path == "/api/spectate/inputs":
            p1 = qparams.get("p1", [""])[0].strip().lower()
            viewer = qparams.get("viewer", ["anon"])[0].strip()[:32] or "anon"
            try:
                since = int(qparams.get("since", ["-1"])[0])
            except ValueError:
                await send_http("400 Bad Request", "text/plain", b"Invalid since parameter")
                return keep_alive
            if not p1:
                await send_http("400 Bad Request", "text/plain", b"Missing p1")
                return keep_alive
            now_ts = time.time()
            st = self.live_streams.get(p1)
            if not st:
                await send_http("404 Not Found", "text/plain", b"Stream not found")
                return keep_alive
            specs = st["spectators"]
            specs[viewer] = now_ts
            for k in [k for k, ts in specs.items() if (now_ts - ts) > 8.0]:
                del specs[k]
            await self.notify_spectator_count_if_changed(p1, st)
            if (now_ts - st.get("last_update", 0.0)) > 10.0:
                await send_http("404 Not Found", "text/plain", b"Stream ended")
                return keep_alive
            recs = [rec for rec in st.get("inputs", []) if rec[0] > since]
            if not recs:
                await send_http("204 No Content", "application/octet-stream", b"")
                return keep_alive
            pkt = b"".join(struct.pack("<IHH", f, b1, b2) for (f, b1, b2) in recs)
            await send_http("200 OK", "application/octet-stream", pkt)
            return keep_alive

        if path == "/api/version":
            if os.path.isfile(manifest_path):
                with open(manifest_path, "rb") as f:
                    raw_manifest = f.read().lstrip(b"\xef\xbb\xbf")
                    await send_http("200 OK", "application/json", raw_manifest)
                return
            ver_file = os.path.join(updates_dir, "version.txt")
            sha_file = os.path.join(updates_dir, "exe_sha256.txt")
            url_file = os.path.join(updates_dir, "url.txt")
            setups = sorted(
                [p for p in glob.glob(os.path.join(updates_dir, "*.exe")) if os.path.basename(p) != "rollback_client.exe"],
                key=os.path.getmtime,
            )
            pkg = setups[-1] if setups else os.path.join(updates_dir, "rollback_client.exe")
            if os.path.isfile(ver_file) and (os.path.isfile(pkg) or os.path.isfile(url_file)):
                with open(ver_file, "r", encoding="utf-8") as vf:
                    ver = vf.read().strip()
                url = "/api/update/download"
                if os.path.isfile(url_file):
                    with open(url_file, "r", encoding="utf-8") as uf:
                        u = uf.read().strip()
                        if u:
                            url = u
                sha_hex = ""
                if os.path.isfile(sha_file):
                    with open(sha_file, "r", encoding="utf-8") as sf:
                        sha_hex = sf.read().strip().lower()
                if not sha_hex and os.path.isfile(pkg):
                    exe_path = os.path.join(updates_dir, "rollback_client.exe")
                    hash_target = exe_path if os.path.isfile(exe_path) else pkg
                    h = hashlib.sha256()
                    with open(hash_target, "rb") as hf:
                        for chunk in iter(lambda: hf.read(65536), b""):
                            h.update(chunk)
                    sha_hex = h.hexdigest()
                pkg_size = os.path.getsize(pkg) if os.path.isfile(pkg) else 1048576
                is_inst = ("setup" in url.lower()) or ("bbattle.exe" in url.lower()) or bool(setups)
                payload = json.dumps({
                    "version": ver,
                    "exe_sha256": sha_hex,
                    "size": pkg_size,
                    "package_type": "installer" if is_inst else "exe",
                    "url": url,
                }).encode("utf-8")
                await send_http("200 OK", "application/json", payload)
                return
            await send_http("404 Not Found", "text/plain", b"No update manifest")
            return

        if path == "/api/update/download":
            setups = sorted(
                [p for p in glob.glob(os.path.join(updates_dir, "*.exe")) if os.path.basename(p) != "rollback_client.exe"],
                key=os.path.getmtime,
            )
            pkg = setups[-1] if setups else os.path.join(updates_dir, "rollback_client.exe")
            if os.path.isfile(pkg):
                pkg_size = os.path.getsize(pkg)
                hdr = (
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    f"Content-Length: {pkg_size}\r\n"
                    "Connection: close\r\n\r\n"
                ).encode("utf-8")
                writer.write(hdr)
                await writer.drain()
                with open(pkg, "rb") as f:
                    while True:
                        chunk = await asyncio.to_thread(f.read, 65536)
                        if not chunk:
                            break
                        writer.write(chunk)
                        await writer.drain()
                return False
            await send_http("404 Not Found", "text/plain", b"No update package")
            return False

        await send_http("404 Not Found", "text/plain", b"Not Found")

    async def handle_client(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
        peer = writer.get_extra_info("peername")
        ip = peer[0] if peer else "127.0.0.1"
        cid = f"c{self._next_id}"
        self._next_id += 1
        session = ClientSession(reader, writer, cid, ip)
        self.clients[cid] = session

        try:
            first_chunk = await asyncio.wait_for(reader.readline(), timeout=15.0)
            if not first_chunk:
                return
            first_text = first_chunk.decode("utf-8", errors="ignore").strip()
            if (first_text.startswith("GET ") or first_text.startswith("POST ")) and " HTTP/" in first_text:
                req_line = first_text
                while True:
                    headers = {}
                    while True:
                        hdr_line = await asyncio.wait_for(reader.readline(), timeout=10.0)
                        if not hdr_line or hdr_line in (b"\r\n", b"\n"):
                            break
                        hstr = hdr_line.decode("utf-8", errors="ignore").strip()
                        if ":" in hstr:
                            k, v = hstr.split(":", 1)
                            headers[k.strip().lower()] = v.strip()
                    keep = await self.handle_http_request(req_line, headers, reader, writer)
                    if not keep:
                        break
                    next_chunk = await asyncio.wait_for(reader.readline(), timeout=10.0)
                    if not next_chunk:
                        break
                    req_line = next_chunk.decode("utf-8", errors="ignore").strip()
                    if not ((req_line.startswith("GET ") or req_line.startswith("POST ")) and " HTTP/" in req_line):
                        break
                return

            if first_text:
                try:
                    msg = json.loads(first_text)
                    await self.handle_message(session, msg)
                except Exception:
                    pass

            while True:
                line = await asyncio.wait_for(reader.readline(), timeout=45.0)
                if not line:
                    break
                text = line.decode("utf-8", errors="ignore").strip()
                if not text:
                    continue
                try:
                    msg = json.loads(text)
                except Exception:
                    continue
                await self.handle_message(session, msg)
        except Exception:
            pass
        finally:
            self.clients.pop(cid, None)
            self.rooms.get(session.room, set()).discard(cid)
            for reg, info in list(self.relays.items()):
                if info.get("session") is session:
                    self.relays.pop(reg, None)
            if session.opponent_id and session.opponent_id in self.clients:
                opp = self.clients[session.opponent_id]
                opp.status = "AVAILABLE"
                opp.opponent_id = None
                opp.is_match_p1 = False
                await opp.send({"type": "OPPONENT_DISCONNECTED", "name": session.name, "reason": "APP_CLOSED"})
            self.live_streams.pop(session.name.lower(), None)
            if session.koth_room_id:
                await self.leave_koth_room(session, "disconnected.")
            if session.room_partner_id or session.hosting_game:
                await self.leave_match_room(session, "disconnected.")
            self.remove_matches_for_client(cid)
            await self.broadcast_open_hosts(session.room)
            await self.broadcast_live_matches(session.room)
            await self.broadcast_koth_rooms(session.room)
            await self.broadcast_player_list(session.room)
            try:
                writer.close()
            except Exception:
                pass

    async def cleanup_loop(self):
        while True:
            await asyncio.sleep(15)
            now = time.time()
            stale = []
            for m in self.active_matches:
                if self._fast_relay and m.get("fast_id"):
                    if self._fast_relay.relay_is_idle(m["fast_id"], 120000) == 1:
                        stale.append(m)
                elif (now - m.get("last_activity", now)) > 120:
                    stale.append(m)
            for m in stale:
                if self._fast_relay and m.get("fast_id"):
                    try:
                        self._fast_relay.relay_remove_1v1(m["fast_id"])
                    except Exception:
                        pass
                if m in self.active_matches:
                    self.active_matches.remove(m)
            for k in [k for k, st in self.live_streams.items() if (now - st.get("last_update", 0.0)) > 15.0]:
                del self.live_streams[k]
            for k, st in list(self.live_streams.items()):
                specs = st.get("spectators", {})
                for sk in [sk for sk, ts in specs.items() if (now - ts) > 8.0]:
                    del specs[sk]
                await self.notify_spectator_count_if_changed(k, st)

    async def stun_poll_loop(self):
        cid_buf = ctypes.create_string_buffer(64)
        ip_buf = ctypes.create_string_buffer(32)
        port_val = ctypes.c_int(0)
        lan_port_val = ctypes.c_int(0)
        use_ex = bool(self._fast_relay and hasattr(self._fast_relay, "relay_pop_stun_event_ex"))
        while True:
            while self._fast_relay and (
                self._fast_relay.relay_pop_stun_event_ex(cid_buf, 64, ip_buf, 32, ctypes.byref(port_val), ctypes.byref(lan_port_val))
                if use_ex
                else self._fast_relay.relay_pop_stun_event(cid_buf, 64, ip_buf, 32, ctypes.byref(port_val))
            ) == 1:
                cid = cid_buf.value.decode("utf-8", errors="ignore").strip()
                ip = ip_buf.value.decode("utf-8", errors="ignore").strip()
                port = int(port_val.value)
                lan_port = int(lan_port_val.value) if use_ex else 0
                sess = self.clients.get(cid)
                if sess:
                    changed = (sess.stun_ip != ip or sess.stun_port != port)
                    sess.stun_ip = ip
                    sess.stun_port = port
                    if 1024 <= lan_port <= 65535:
                        sess.lan_port = lan_port
                    if changed:
                        logger.info(f"STUN: {sess.name} ({cid}) -> {ip}:{port}")
                        asyncio.create_task(self.broadcast_player_list(sess.room))
                    await sess.send({"type": "STUN_ACK", "stun_ip": ip, "stun_port": port})
            await asyncio.sleep(0.05)

    async def start(self):
        loop = asyncio.get_running_loop()
        if not self._fast_relay:
            await loop.create_datagram_endpoint(lambda: UDPRelayProtocol(self), local_addr=("0.0.0.0", UDP_PORT))
        else:
            asyncio.create_task(self.stun_poll_loop())
        server = await asyncio.start_server(self.handle_client, "0.0.0.0", LOBBY_PORT)
        try:
            await loop.create_datagram_endpoint(lambda: UDPVoiceRelayProtocol(), local_addr=("0.0.0.0", VOICE_PORT))
            logger.info(f"Voice Relay UDP listening on 0.0.0.0:{VOICE_PORT}")
        except Exception as exc:
            logger.warning(f"Voice Relay UDP failed to bind port {VOICE_PORT}: {exc}")
        logger.info(f"Rollback Lobby TCP listening on 0.0.0.0:{LOBBY_PORT} (Public IP: {self.public_ip})")
        asyncio.create_task(self.cleanup_loop())
        async with server:
            await server.serve_forever()


class UDPVoiceRelayProtocol(asyncio.DatagramProtocol):
    """Lightweight UDP voice relay for room/match/spectator voice chat (port 7006).

    Packet format:
      [0..1]   magic 'S', 'V'
      [2]      type: 1=join/keepalive, 2=audio, 3=leave
      [3]      room_len (1..64)
      [4]      name_len (0..32)
      [5]      flags
      [6..]    room_utf8 + name_utf8 + payload (8-bit u-law 16kHz mono audio)
    """

    def __init__(self):
        self.transport = None
        # room_key -> {addr: last_seen_monotonic}
        self.rooms = {}

    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, addr):
        if len(data) < 6 or data[0] != 0x53 or data[1] != 0x56:  # 'SV'
            return
        ptype = data[2]
        rlen = data[3]
        nlen = data[4]
        if rlen == 0 or rlen > 64 or nlen > 32 or len(data) < 6 + rlen + nlen:
            return
        room_key = data[6 : 6 + rlen].decode("utf-8", errors="ignore").strip().lower()
        if not room_key:
            return

        now = time.monotonic()
        peers = self.rooms.get(room_key)

        if ptype == 3:  # leave
            if peers and addr in peers:
                del peers[addr]
                if not peers:
                    del self.rooms[room_key]
            return

        if peers is None:
            peers = {}
            self.rooms[room_key] = peers
        peers[addr] = now

        # Lazily prune stale peers (> 10s without packet/keepalive)
        if len(peers) > 1:
            stale = [a for a, ts in peers.items() if (now - ts) > 10.0]
            for a in stale:
                del peers[a]

        if ptype == 2 and self.transport is not None and len(data) <= 1400:
            for dst in list(peers.keys()):
                if dst != addr:
                    try:
                        self.transport.sendto(data, dst)
                    except Exception:
                        pass


if __name__ == "__main__":
    asyncio.run(RollbackLobbyServer().start())
