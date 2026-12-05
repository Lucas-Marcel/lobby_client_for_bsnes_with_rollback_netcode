#!/usr/bin/env python3
"""
Standalone Regional UDP Relay Node (South America / BR) for Rollback Client.
Runs alongside MAME-Midway-GGPO's relay_server.py on the same GCP VM using port 7005.
"""

import asyncio
import json
import logging
import os
import socket
import time
from typing import Dict, List, Tuple

logging.basicConfig(
    level=logging.INFO,
    format="[%(asctime)s] [RELAY-%(levelname)s] %(message)s",
    datefmt="%H:%M:%S",
)
logger = logging.getLogger("RollbackRelay")

RELAY_REGION = os.environ.get("RELAY_REGION", "BR")
RELAY_PORT = int(os.environ.get("RELAY_PORT", "7005"))
MASTER_LOBBY_HOST = os.environ.get("MASTER_LOBBY_HOST", "34.23.195.229")
MASTER_LOBBY_PORT = int(os.environ.get("MASTER_LOBBY_PORT", "7078"))
PUBLIC_IP = os.environ.get("PUBLIC_IP", "34.39.206.223")


class RegionalUDPProtocol(asyncio.DatagramProtocol):
    def __init__(self, node: "RegionalRelayNode"):
        self.node = node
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
        logger.info(f"Regional UDP Relay listening on 0.0.0.0:{RELAY_PORT} (Public IP: {PUBLIC_IP})")

    def datagram_received(self, data: bytes, addr: Tuple[str, int]):
        is_punch = data.startswith(b"ROLLBACK_PUNCH") or data.startswith(b"RELAY_PUNCH")
        now_ts = time.time()

        mapping = self.node.endpoint_to_match.get(addr)
        if mapping:
            match, role = mapping
            target_key = "p2_addr" if role == "p1" else "p1_addr"
            match["last_activity"] = now_ts
            if not is_punch:
                target = match.get(target_key)
                if target:
                    self.transport.sendto(data, target)
            return

        for m in list(self.node.active_matches):
            is_p1 = False
            is_p2 = False
            if m["p1_ip"] != "0.0.0.0" and m["p2_ip"] != "0.0.0.0" and m["p1_ip"] != m["p2_ip"]:
                if addr[0] == m["p1_ip"]:
                    is_p1 = True
                elif addr[0] == m["p2_ip"]:
                    is_p2 = True
            elif data.startswith(b"RELAY_PUNCH:"):
                slot = data.decode("utf-8", errors="ignore").split(":", 1)[1].strip()
                if slot == "1" and not m.get("p1_addr"):
                    is_p1 = True
                elif slot == "2" and not m.get("p2_addr"):
                    is_p2 = True

            if is_p1:
                old = m.get("p1_addr")
                if old and old in self.node.endpoint_to_match:
                    del self.node.endpoint_to_match[old]
                m["p1_addr"] = addr
                self.node.endpoint_to_match[addr] = (m, "p1")
                m["last_activity"] = now_ts
                logger.info(f"Bound P1 {m['p1_name']} -> {addr}")
                if not is_punch and m.get("p2_addr"):
                    self.transport.sendto(data, m["p2_addr"])
                return
            if is_p2:
                old = m.get("p2_addr")
                if old and old in self.node.endpoint_to_match:
                    del self.node.endpoint_to_match[old]
                m["p2_addr"] = addr
                self.node.endpoint_to_match[addr] = (m, "p2")
                m["last_activity"] = now_ts
                logger.info(f"Bound P2 {m['p2_name']} -> {addr}")
                if not is_punch and m.get("p1_addr"):
                    self.transport.sendto(data, m["p1_addr"])
                return


class RegionalRelayNode:
    def __init__(self):
        self.active_matches: List[dict] = []
        self.endpoint_to_match: Dict[Tuple[str, int], Tuple[dict, str]] = {}

    async def control_loop(self):
        while True:
            try:
                reader, writer = await asyncio.open_connection(MASTER_LOBBY_HOST, MASTER_LOBBY_PORT)
                reg = json.dumps({
                    "type": "RELAY_REGISTER",
                    "region": RELAY_REGION,
                    "public_ip": PUBLIC_IP,
                    "port": RELAY_PORT,
                }) + "\n"
                writer.write(reg.encode("utf-8"))
                await writer.drain()
                logger.info(f"Connected & registered with Master Lobby {MASTER_LOBBY_HOST}:{MASTER_LOBBY_PORT}")

                async def _ping_sender():
                    while True:
                        await asyncio.sleep(20)
                        writer.write(b'{"type":"RELAY_PING"}\n')
                        await writer.drain()

                ping_task = asyncio.create_task(_ping_sender())
                try:
                    while True:
                        line = await asyncio.wait_for(reader.readline(), timeout=60.0)
                        if not line:
                            break
                        msg = json.loads(line.decode("utf-8", errors="ignore").strip())
                        if msg.get("type") == "NEW_RELAY_MATCH":
                            m = msg.get("match", {})
                            m["p1_addr"] = None
                            m["p2_addr"] = None
                            m["last_activity"] = time.time()
                            self.active_matches.append(m)
                            logger.info(f"Registered relay match: {m.get('p1_name')} vs {m.get('p2_name')}")
                finally:
                    ping_task.cancel()
                    try:
                        writer.close()
                    except Exception:
                        pass
            except Exception as e:
                logger.warning(f"Master lobby connection error: {e} (retrying in 5s)")
                await asyncio.sleep(5)

    async def cleanup_loop(self):
        while True:
            await asyncio.sleep(15)
            now = time.time()
            kept = []
            for m in self.active_matches:
                if (now - m.get("last_activity", now)) > 120:
                    for k in ("p1_addr", "p2_addr"):
                        ep = m.get(k)
                        if ep and ep in self.endpoint_to_match:
                            del self.endpoint_to_match[ep]
                else:
                    kept.append(m)
            self.active_matches = kept

    async def start(self):
        loop = asyncio.get_running_loop()
        await loop.create_datagram_endpoint(lambda: RegionalUDPProtocol(self), local_addr=("0.0.0.0", RELAY_PORT))
        await asyncio.gather(self.control_loop(), self.cleanup_loop())


if __name__ == "__main__":
    asyncio.run(RegionalRelayNode().start())
