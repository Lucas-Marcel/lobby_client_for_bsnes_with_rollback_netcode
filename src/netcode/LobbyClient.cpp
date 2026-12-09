#include "netcode/LobbyClient.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace client::netcode {

namespace {

std::string hhmm_now() {
    const std::time_t now = std::time(nullptr);
    std::tm tm_now{};
#ifdef _WIN32
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", tm_now.tm_hour, tm_now.tm_min);
    return buf;
}

ui::PlayerStatus parse_status(const std::string& s) {
    if (s == "PLAYING") return ui::PlayerStatus::Playing;
    if (s == "AWAY" || s == "BUSY") return ui::PlayerStatus::Away;
    return ui::PlayerStatus::Available;
}

#ifdef _WIN32
std::string get_local_lan_ip(SOCKET tcp_sock) {
    sockaddr_in local{};
    int len = sizeof(local);
    if (tcp_sock != INVALID_SOCKET && getsockname(tcp_sock, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
        char buf[INET_ADDRSTRLEN]{};
        if (inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf)) != nullptr) {
            return buf;
        }
    }
    return "";
}

bool resolve_udp_endpoint(const std::string& host, int port, sockaddr_in& out_addr) {
    if (host.empty() || port <= 0) return false;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;

    addrinfo* res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return false;
    }
    std::memcpy(&out_addr, res->ai_addr, sizeof(sockaddr_in));
    freeaddrinfo(res);
    return true;
}
#endif

} // namespace

LobbyClient::LobbyClient() {
#ifdef _WIN32
    WSADATA wsa{};
    m_wsa_init = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    m_socket = static_cast<uintptr_t>(INVALID_SOCKET);
#endif
}

LobbyClient::~LobbyClient() {
#ifdef _WIN32
    if (m_socket != static_cast<uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(m_socket));
        m_socket = static_cast<uintptr_t>(INVALID_SOCKET);
    }
    if (m_wsa_init) {
        WSACleanup();
        m_wsa_init = false;
    }
#endif
}

void LobbyClient::set_callbacks(LobbyClientCallbacks callbacks) {
    m_callbacks = std::move(callbacks);
}

void LobbyClient::disconnect(ui::LobbyState& state) {
#ifdef _WIN32
    if (m_socket != static_cast<uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(m_socket));
        m_socket = static_cast<uintptr_t>(INVALID_SOCKET);
    }
    close_probe_socket();
#endif
    m_connected = false;
    m_connecting = false;
    m_stun_confirmed = false;
    m_in_match = false;
    m_self_server_ping_ms = 0;
    m_last_reported_ping_ms = 0;
    m_peer_pings.clear();
    m_my_id.clear();
    m_public_ip.clear();
    m_recv_buf.clear();
    state.connected = false;
}

void LobbyClient::set_in_match(bool in_match) {
    m_in_match = in_match;
    if (in_match) {
        close_probe_socket();
    } else {
        m_last_stun = {};
        m_last_p2p_ping = {};
    }
}

void LobbyClient::send_login(const ui::LobbyState& state) {
#ifdef _WIN32
    m_self_name = state.profile.nickname;
    m_server_host = state.profile.server_host;
    m_stun_confirmed = false;
    m_last_stun = {};

    nlohmann::json login = {
        {"type", "LOGIN"},
        {"name", state.profile.nickname},
        {"room", "rollback-main"},
        {"status", state.profile.available ? "AVAILABLE" : "AWAY"},
        {"country", state.profile.country},
        {"avatar", state.profile.avatar_idx}
    };
    const std::string lan_ip = get_local_lan_ip(static_cast<SOCKET>(m_socket));
    if (!lan_ip.empty()) {
        login["lan_ip"] = lan_ip;
    }
    send_json_line(login.dump());
#else
    (void)state;
#endif
}

void LobbyClient::try_connect(ui::LobbyState& state) {
#ifdef _WIN32
    if (!m_wsa_init) return;
    const auto now = std::chrono::steady_clock::now();
    if (m_last_attempt.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::seconds>(now - m_last_attempt).count() < 5) {
        return;
    }
    m_last_attempt = now;

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* res = nullptr;
    const std::string port_str = std::to_string(state.profile.server_port);
    if (getaddrinfo(state.profile.server_host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return;
    }

    SOCKET sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock == INVALID_SOCKET) {
        freeaddrinfo(res);
        return;
    }

    int ka = 1;
    setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&ka), sizeof(ka));
    u_long nonblock = 1;
    ioctlsocket(sock, FIONBIO, &nonblock);

    const int rc = ::connect(sock, res->ai_addr, static_cast<int>(res->ai_addrlen));
    freeaddrinfo(res);

    if (rc == 0) {
        m_socket = static_cast<uintptr_t>(sock);
        m_connected = true;
        m_connecting = false;
        state.connected = true;
        state.status_banner = "Connected";
        send_login(state);
    } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
        m_socket = static_cast<uintptr_t>(sock);
        m_connecting = true;
    } else {
        closesocket(sock);
    }
#else
    (void)state;
#endif
}

void LobbyClient::poll(ui::LobbyState& state) {
#ifdef _WIN32
    if (!m_connected && !m_connecting) {
        try_connect(state);
        return;
    }

    SOCKET sock = static_cast<SOCKET>(m_socket);
    if (sock == INVALID_SOCKET) {
        disconnect(state);
        return;
    }

    if (m_connecting) {
        fd_set wfds, efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(sock, &wfds);
        FD_SET(sock, &efds);
        timeval tv{0, 0};
        const int sel = select(0, nullptr, &wfds, &efds, &tv);
        if (sel > 0) {
            if (FD_ISSET(sock, &efds)) {
                disconnect(state);
                return;
            }
            if (FD_ISSET(sock, &wfds)) {
                m_connecting = false;
                m_connected = true;
                state.connected = true;
                state.status_banner = "Connected";
                send_login(state);
            }
        }
        return;
    }

    // Periodic STUN probe / NAT keepalive + direct P2P UDP ping probes
    const auto now = std::chrono::steady_clock::now();
    if (!m_in_match && !m_my_id.empty()) {
        ensure_probe_socket();
        const int stun_interval = m_stun_confirmed ? 15 : 2;
        if (m_last_stun.time_since_epoch().count() == 0 ||
            std::chrono::duration_cast<std::chrono::seconds>(now - m_last_stun).count() >= stun_interval) {
            m_last_stun = now;
            send_stun_probe(state);
        }
        poll_p2p_pings(state);
    }

    // Periodic TCP RTT measurement + heartbeat (every 5s in lobby, 15s during match)
    const int tcp_ping_interval = m_in_match ? 15 : 5;
    if (m_last_tcp_ping.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::seconds>(now - m_last_tcp_ping).count() >= tcp_ping_interval) {
        m_last_tcp_ping = now;
        const auto ts_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        send_json_line(nlohmann::json({{"type", "PING"}, {"ts", ts_ms}}).dump());
    }

    char buf[4096];
    for (;;) {
        const int n = recv(sock, buf, sizeof(buf), 0);
        if (n > 0) {
            m_recv_buf.append(buf, static_cast<size_t>(n));
        } else if (n == 0) {
            disconnect(state);
            state.status_banner = "Disconnected (retrying...)";
            return;
        } else {
            const int err = WSAGetLastError();
            if (err != WSAEWOULDBLOCK) {
                disconnect(state);
                state.status_banner = "Disconnected (retrying...)";
                return;
            }
            break;
        }
    }

    size_t nl = 0;
    while ((nl = m_recv_buf.find('\n')) != std::string::npos) {
        std::string line = m_recv_buf.substr(0, nl);
        m_recv_buf.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            handle_line(line, state);
        }
    }
#else
    (void)state;
#endif
}

void LobbyClient::handle_line(const std::string& line, ui::LobbyState& state) {
    nlohmann::json msg;
    try {
        msg = nlohmann::json::parse(line);
    } catch (...) {
        return;
    }

    const std::string type = msg.value("type", "");
    if (type == "WELCOME") {
        m_my_id = msg.value("id", "");
        const std::string ip = msg.value("ip", "");
        if (!ip.empty()) {
            m_public_ip = ip;
        }
        m_server_udp_port = msg.value("udp_port", 7005);
        state.open_hosts.clear();
        state.live_matches.clear();
        state.chat_messages.push_back({hhmm_now(), "SYSTEM", "Connected to Rollback Lobby.", true});
        state.scroll_chat_to_bottom = true;
        m_last_stun = std::chrono::steady_clock::now();
        m_last_tcp_ping = m_last_stun;
        send_stun_probe(state);
        const auto ts_ms = std::chrono::duration_cast<std::chrono::milliseconds>(m_last_stun.time_since_epoch()).count();
        send_json_line(nlohmann::json({{"type", "PING"}, {"ts", ts_ms}}).dump());
    } else if (type == "PONG") {
        if (msg.contains("ts") && msg["ts"].is_number_integer()) {
            const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()
            ).count();
            const int rtt = static_cast<int>(std::clamp<int64_t>(now_ms - msg["ts"].get<int64_t>(), 1, 999));
            m_self_server_ping_ms = (m_self_server_ping_ms == 0)
                ? rtt
                : ((m_self_server_ping_ms * 2 + rtt) / 3);
            if (m_last_reported_ping_ms == 0 || std::abs(m_self_server_ping_ms - m_last_reported_ping_ms) >= 2) {
                m_last_reported_ping_ms = m_self_server_ping_ms;
                send_json_line(nlohmann::json({{"type", "PING_REPORT"}, {"ping", m_self_server_ping_ms}}).dump());
            }
            refresh_player_pings(state);
        }
    } else if (type == "STUN_ACK") {
        m_stun_confirmed = true;
        const std::string stun_ip = msg.value("stun_ip", "");
        if (!stun_ip.empty()) {
            m_public_ip = stun_ip;
        }
    } else if (type == "PLAYERS" && msg.contains("players") && msg["players"].is_array()) {
        state.players.clear();
        for (const auto& item : msg["players"]) {
            ui::PlayerInfo p;
            p.id             = item.value("id", "");
            p.name           = item.value("name", "Player");
            p.country        = item.value("country", "US");
            p.avatar_idx     = item.value("avatar", 0);
            p.server_ping_ms = item.value("ping", 0);
            p.p2p_ip         = item.value("p2p_ip", "");
            p.p2p_port       = item.value("p2p_port", 7000);
            p.lan_ip         = item.value("lan_ip", "");
            p.status         = parse_status(item.value("status", "AVAILABLE"));
            p.is_self        = (p.name == m_self_name);
            state.players.push_back(std::move(p));
        }
        refresh_player_pings(state);
    } else if (type == "CHAT") {
        const std::string sender = msg.value("sender", msg.value("from", "SYSTEM"));
        const std::string text   = msg.value("text", "");
        if (!text.empty()) {
            state.chat_messages.push_back({hhmm_now(), sender, text, sender == "SYSTEM"});
            state.scroll_chat_to_bottom = true;
        }
    } else if (type == "ROOM_JOINED") {
        state.match_room.active = true;
        state.match_room.host_id = msg.value("host_id", "");
        state.match_room.host_name = msg.value("host_name", "");
        state.match_room.guest_id = msg.value("guest_id", "");
        state.match_room.guest_name = msg.value("guest_name", "");
        state.match_room.game = msg.value("game", state.match_room.game);
        state.match_room.mode = msg.value("mode", "P2P");
        state.match_room.delay_frames = msg.value("delay", 0);
        state.match_room.is_host = (state.match_room.host_name == m_self_name);
        state.match_room.chat_messages.push_back({
            hhmm_now(), "SYSTEM", state.match_room.guest_name + " joined the room!", true
        });
        state.match_room.scroll_to_bottom = true;
    } else if (type == "ROOM_CHAT") {
        const std::string sender = msg.value("sender", "Player");
        const std::string text = msg.value("text", "");
        if (!text.empty()) {
            state.match_room.chat_messages.push_back({hhmm_now(), sender, text, false});
            state.match_room.scroll_to_bottom = true;
        }
    } else if (type == "ROOM_DELAY") {
        state.match_room.delay_frames = msg.value("delay", state.match_room.delay_frames);
    } else if (type == "ROOM_CLOSED") {
        const std::string reason = msg.value("reason", "Room closed.");
        state.match_room = ui::MatchRoomState{};
        state.is_hosting = false;
        state.hosted_game.clear();
        if (m_callbacks.on_system_message) {
            m_callbacks.on_system_message(reason);
        }
    } else if (type == "OPEN_HOSTS" && msg.contains("hosts") && msg["hosts"].is_array()) {
        state.open_hosts.clear();
        for (const auto& item : msg["hosts"]) {
            ui::HostedRoom h;
            h.host_id      = item.value("host_id", "");
            h.host_name    = item.value("host_name", "Host");
            h.game         = item.value("game", "");
            h.delay_frames = item.value("delay", 0);
            h.is_self      = (h.host_name == m_self_name);
            state.open_hosts.push_back(std::move(h));
        }
    } else if (type == "LIVE_MATCHES" && msg.contains("matches") && msg["matches"].is_array()) {
        state.live_matches.clear();
        for (const auto& item : msg["matches"]) {
            ui::LiveMatch m;
            m.id         = item.value("id", "");
            m.p1_name    = item.value("p1_name", "P1");
            m.p2_name    = item.value("p2_name", "P2");
            m.p1_country = item.value("p1_country", "US");
            m.p2_country = item.value("p2_country", "US");
            m.emulator   = item.value("emulator", "bsnes");
            m.game       = item.value("game", "");
            m.format     = item.value("format", "FT2");
            m.spectators = item.value("spectators", 0);
            state.live_matches.push_back(std::move(m));
        }
    } else if (type == "CHALLENGE_INCOMING") {
        ui::IncomingChallenge inc;
        inc.from_id         = msg.value("from_id", "");
        inc.challenger_name = msg.value("from_name", "Opponent");
        inc.emulator        = msg.value("emulator", "mame");
        inc.game            = msg.value("game", "umk3");
        inc.format_num      = msg.value("format", 2);
        inc.format          = (inc.format_num == 3) ? "FT3" : "FT2";
        inc.mode            = msg.value("mode", "P2P");
        inc.delay_frames    = msg.value("delay", 0);
        state.incoming_challenge = inc;
        if (m_callbacks.on_incoming_challenge) {
            m_callbacks.on_incoming_challenge(inc);
        }
    } else if (type == "CHALLENGE_REJECTED") {
        const std::string from = msg.value("from_name", "Opponent");
        const std::string reason = msg.value("reason", "Challenge declined.");
        if (m_callbacks.on_system_message) {
            m_callbacks.on_system_message(from + ": " + reason);
        }
    } else if (type == "MATCH_START") {
        MatchStartInfo info;
        info.role          = msg.value("role", "HOST");
        info.mode          = msg.value("mode", "P2P");
        info.opponent_name = msg.value("opponent_name", "Opponent");
        info.opponent_ip   = msg.value("opponent_ip", "127.0.0.1");
        info.local_port    = msg.value("local_port", 7000);
        info.remote_port   = msg.value("remote_port", 7001);
        info.delay         = msg.value("delay", 0);
        info.format        = msg.value("format", 2);
        info.emulator      = msg.value("emulator", "mame");
        info.game          = msg.value("game", "");
        if (m_callbacks.on_match_start) {
            m_callbacks.on_match_start(info);
        }
    } else if (type == "OPPONENT_DISCONNECTED") {
        const std::string opp_name = msg.value("name", "Opponent");
        const std::string reason = msg.value("reason", "Disconnected");
        if (m_callbacks.on_system_message) {
            m_callbacks.on_system_message(opp_name + " disconnected (" + reason + ").");
        }
        if (m_callbacks.on_opponent_disconnected) {
            m_callbacks.on_opponent_disconnected(opp_name, reason);
        }
    } else if (type == "MATCH_CHAT") {
        const std::string sender = msg.value("sender", "Player");
        const std::string text = msg.value("text", "");
        if (text == "__BSNES_APP_CLOSED__") {
            if (sender != m_self_name && m_callbacks.on_opponent_disconnected) {
                m_callbacks.on_opponent_disconnected(sender, "APP_CLOSED");
            }
        } else if (!text.empty() && m_callbacks.on_match_chat) {
            m_callbacks.on_match_chat(sender, text);
        }
    }
}

void LobbyClient::send_chat(const std::string& text) {
    if (!m_connected || text.empty()) return;
    send_json_line(nlohmann::json({{"type", "CHAT"}, {"text", text}}).dump());
}

void LobbyClient::send_challenge(const ui::ChallengeDraft& draft) {
    if (!m_connected) return;
    nlohmann::json msg = {
        {"type", "CHALLENGE_REQ"},
        {"target_id", draft.target_player_id},
        {"emulator", draft.emulator_id},
        {"game", draft.game_name},
        {"format", draft.format_idx == 1 ? 3 : 2},
        {"delay", draft.delay_frames},
        {"mode", draft.mode_idx == 1 ? "RELAY" : "P2P"}
    };
    send_json_line(msg.dump());
}

void LobbyClient::send_challenge_response(const ui::IncomingChallenge& inc, bool accept) {
    if (!m_connected) return;
    nlohmann::json msg = {
        {"type", "CHALLENGE_RESP"},
        {"from_id", inc.from_id},
        {"accept", accept},
        {"emulator", inc.emulator},
        {"game", inc.game},
        {"format", inc.format_num},
        {"delay", inc.delay_frames},
        {"mode", inc.mode}
    };
    send_json_line(msg.dump());
}

void LobbyClient::send_host_open(const std::string& game, int delay, const std::string& mode) {
    if (!m_connected || game.empty()) return;
    send_json_line(nlohmann::json({
        {"type", "HOST_OPEN"},
        {"emulator", "bsnes"},
        {"game", game},
        {"delay", delay},
        {"mode", mode}
    }).dump());
}

void LobbyClient::send_host_cancel() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "HOST_CANCEL"}}).dump());
}

void LobbyClient::send_host_join(const std::string& host_id) {
    if (!m_connected || host_id.empty()) return;
    send_json_line(nlohmann::json({
        {"type", "HOST_JOIN"},
        {"host_id", host_id}
    }).dump());
}

void LobbyClient::send_room_chat(const std::string& text) {
    if (!m_connected || text.empty()) return;
    send_json_line(nlohmann::json({{"type", "ROOM_CHAT"}, {"text", text}}).dump());
}

void LobbyClient::send_room_delay(int delay_frames) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "ROOM_DELAY"}, {"delay", delay_frames}}).dump());
}

void LobbyClient::send_room_start(int delay_frames) {
    if (!m_connected) return;
    nlohmann::json j = {{"type", "ROOM_START"}};
    if (delay_frames >= 0) j["delay"] = delay_frames;
    send_json_line(j.dump());
}

void LobbyClient::send_room_leave() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "ROOM_LEAVE"}}).dump());
}

void LobbyClient::send_status(bool available) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "STATUS"}, {"status", available ? "AVAILABLE" : "AWAY"}}).dump());
}

void LobbyClient::send_avatar(int avatar_idx) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "AVATAR"}, {"avatar", avatar_idx}}).dump());
}

void LobbyClient::send_profile_update(const ui::LobbyState& state) {
    m_self_name = state.profile.nickname;
    if (!m_connected) return;
    send_json_line(nlohmann::json({
        {"type", "PROFILE_UPDATE"},
        {"name", state.profile.nickname},
        {"status", state.profile.available ? "AVAILABLE" : "AWAY"},
        {"avatar", state.profile.avatar_idx}
    }).dump());
}

void LobbyClient::send_match_chat(const std::string& text) {
    if (!m_connected || text.empty()) return;
    send_json_line(nlohmann::json({{"type", "MATCH_CHAT"}, {"text", text}}).dump());
}

void LobbyClient::send_match_finish() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "MATCH_FINISH"}}).dump());
}

void LobbyClient::ensure_probe_socket() {
#ifdef _WIN32
    if (!m_wsa_init || m_probe_sock != static_cast<uintptr_t>(INVALID_SOCKET)) return;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;
    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);
    sockaddr_in local_bind{};
    local_bind.sin_family = AF_INET;
    local_bind.sin_port = htons(7000);
    local_bind.sin_addr.s_addr = INADDR_ANY;
    if (bind(s, reinterpret_cast<sockaddr*>(&local_bind), sizeof(local_bind)) != 0) {
        local_bind.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&local_bind), sizeof(local_bind)) != 0) {
            closesocket(s);
            return;
        }
    }
    m_probe_sock = static_cast<uintptr_t>(s);
#endif
}

void LobbyClient::close_probe_socket() {
#ifdef _WIN32
    if (m_probe_sock != static_cast<uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(m_probe_sock));
        m_probe_sock = static_cast<uintptr_t>(INVALID_SOCKET);
    }
#endif
}

void LobbyClient::refresh_player_pings(ui::LobbyState& state) {
    const auto now = std::chrono::steady_clock::now();
    for (auto& p : state.players) {
        if (p.is_self) {
            p.ping_ms = 0;
            continue;
        }
        auto it = m_peer_pings.find(p.id);
        if (it != m_peer_pings.end() && it->second.direct_ping_ms > 0 &&
            std::chrono::duration_cast<std::chrono::seconds>(now - it->second.last_direct_pong).count() <= 12) {
            p.ping_ms = it->second.direct_ping_ms;
        } else if (m_self_server_ping_ms > 0 && p.server_ping_ms > 0) {
            p.ping_ms = std::clamp(m_self_server_ping_ms + p.server_ping_ms, 1, 999);
        } else if (p.server_ping_ms > 0) {
            p.ping_ms = p.server_ping_ms;
        } else {
            p.ping_ms = 0;
        }
    }
}

void LobbyClient::poll_p2p_pings(ui::LobbyState& state) {
#ifdef _WIN32
    if (m_probe_sock == static_cast<uintptr_t>(INVALID_SOCKET) || m_my_id.empty()) return;
    SOCKET s = static_cast<SOCKET>(m_probe_sock);
    const auto now = std::chrono::steady_clock::now();
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();

    char buf[128];
    sockaddr_in from{};
    int from_len = sizeof(from);
    bool updated = false;
    for (;;) {
        const int n = recvfrom(s, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (n <= 0) break;
        buf[n] = '\0';
        std::string pkt(buf, static_cast<size_t>(n));
        if (pkt.rfind("P2P_PING:", 0) == 0) {
            const size_t c2 = pkt.find(':', 9);
            if (c2 != std::string::npos) {
                const std::string reply = "P2P_PONG:" + m_my_id + ":" + pkt.substr(c2 + 1);
                sendto(s, reply.data(), static_cast<int>(reply.size()), 0,
                       reinterpret_cast<const sockaddr*>(&from), from_len);
            }
        } else if (pkt.rfind("P2P_PONG:", 0) == 0) {
            const size_t c2 = pkt.find(':', 9);
            if (c2 != std::string::npos) {
                const std::string peer_id = pkt.substr(9, c2 - 9);
                try {
                    const int64_t sent_ms = std::stoll(pkt.substr(c2 + 1));
                    const int rtt = static_cast<int>(std::clamp<int64_t>(now_ms - sent_ms, 1, 999));
                    auto& ps = m_peer_pings[peer_id];
                    ps.direct_ping_ms = (ps.direct_ping_ms == 0) ? rtt : ((ps.direct_ping_ms * 2 + rtt) / 3);
                    ps.last_direct_pong = now;
                    updated = true;
                } catch (...) {
                }
            }
        }
        from_len = sizeof(from);
    }

    if (m_last_p2p_ping.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::seconds>(now - m_last_p2p_ping).count() >= 3) {
        m_last_p2p_ping = now;
        const std::string payload = "P2P_PING:" + m_my_id + ":" + std::to_string(now_ms);
        for (const auto& p : state.players) {
            if (p.is_self || p.p2p_ip.empty()) continue;
            const bool same_public = (!p.lan_ip.empty() && !m_public_ip.empty() && p.p2p_ip == m_public_ip);
            const std::string& target_ip = same_public ? p.lan_ip : p.p2p_ip;
            const int target_port = same_public ? 7000 : (p.p2p_port > 0 ? p.p2p_port : 7000);
            sockaddr_in peer_addr{};
            if (resolve_udp_endpoint(target_ip, target_port, peer_addr)) {
                sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
                       reinterpret_cast<const sockaddr*>(&peer_addr), sizeof(peer_addr));
            }
        }
    }

    if (updated) {
        refresh_player_pings(state);
    }
#else
    (void)state;
#endif
}

void LobbyClient::send_stun_probe(const ui::LobbyState& state) {
#ifdef _WIN32
    if (!m_wsa_init || m_my_id.empty()) return;
    const std::string& host = m_server_host.empty() ? state.profile.server_host : m_server_host;
    sockaddr_in server_addr{};
    if (!resolve_udp_endpoint(host, m_server_udp_port, server_addr)) return;

    ensure_probe_socket();
    if (m_probe_sock == static_cast<uintptr_t>(INVALID_SOCKET)) return;
    SOCKET s = static_cast<SOCKET>(m_probe_sock);

    const std::string payload = "STUN_PROBE:" + m_my_id;
    for (int p = 0; p < 3; ++p) {
        sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
               reinterpret_cast<const sockaddr*>(&server_addr), sizeof(server_addr));
        if (p < 2) Sleep(20);
    }
#else
    (void)state;
#endif
}

void LobbyClient::punch_peer(
    int local_port,
    const std::string& remote_ip,
    int remote_port,
    const std::string& mode,
    bool is_host
) {
#ifdef _WIN32
    sockaddr_in peer_addr{};
    if (!resolve_udp_endpoint(remote_ip, remote_port, peer_addr)) return;

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;

    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in local_bind{};
    local_bind.sin_family = AF_INET;
    local_bind.sin_port = htons(static_cast<u_short>(local_port));
    local_bind.sin_addr.s_addr = INADDR_ANY;
    if (bind(s, reinterpret_cast<sockaddr*>(&local_bind), sizeof(local_bind)) == 0) {
        const std::string payload = (mode == "RELAY")
            ? (std::string("RELAY_PUNCH:") + (is_host ? "1" : "2"))
            : std::string("ROLLBACK_PUNCH");
        const int count = (mode == "RELAY") ? 3 : 5;
        for (int i = 0; i < count; ++i) {
            sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
                   reinterpret_cast<const sockaddr*>(&peer_addr), sizeof(peer_addr));
            if (i + 1 < count) Sleep(15);
        }
    }
    closesocket(s);
#else
    (void)local_port;
    (void)remote_ip;
    (void)remote_port;
    (void)mode;
    (void)is_host;
#endif
}

void LobbyClient::send_json_line(const std::string& json_str) {
#ifdef _WIN32
    if (!m_connected || m_socket == static_cast<uintptr_t>(INVALID_SOCKET)) return;
    std::string payload = json_str + "\n";
    send(static_cast<SOCKET>(m_socket), payload.data(), static_cast<int>(payload.size()), 0);
#else
    (void)json_str;
#endif
}

} // namespace client::netcode
