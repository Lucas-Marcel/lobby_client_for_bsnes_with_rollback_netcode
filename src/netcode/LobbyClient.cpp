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
    stop_ping_worker();
    if (m_connect_thread.joinable()) {
        m_connect_thread.join();
    }
#ifdef _WIN32
    {
        std::lock_guard<std::mutex> lk(m_connect_mtx);
        if (m_pending_socket != static_cast<uintptr_t>(INVALID_SOCKET)) {
            closesocket(static_cast<SOCKET>(m_pending_socket));
            m_pending_socket = static_cast<uintptr_t>(INVALID_SOCKET);
        }
    }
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
    stop_ping_worker();
#ifdef _WIN32
    {
        std::lock_guard<std::mutex> lk(m_connect_mtx);
        if (m_pending_socket != static_cast<uintptr_t>(INVALID_SOCKET)) {
            closesocket(static_cast<SOCKET>(m_pending_socket));
            m_pending_socket = static_cast<uintptr_t>(INVALID_SOCKET);
        }
        m_pending_connected = false;
        m_pending_connecting = false;
    }
    if (m_socket != static_cast<uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(m_socket));
        m_socket = static_cast<uintptr_t>(INVALID_SOCKET);
    }
#endif
    m_connected = false;
    m_connecting = false;
    m_stun_confirmed = false;
    m_in_match = false;
    {
        std::lock_guard<std::mutex> lk(m_ping_mtx);
        m_self_server_ping_ms = 0;
        m_last_reported_ping_ms = 0;
        m_peer_targets.clear();
        m_peer_pings.clear();
        m_my_id.clear();
        m_public_ip.clear();
    }
    m_recv_buf.clear();
    state.connected = false;
}

void LobbyClient::set_in_match(bool in_match) {
    m_in_match = in_match;
    if (in_match) {
        stop_ping_worker();
    } else {
        std::lock_guard<std::mutex> lk(m_ping_mtx);
        m_stun_confirmed = false;
    }
}

void LobbyClient::send_login(const ui::LobbyState& state) {
#ifdef _WIN32
    m_self_name = state.profile.nickname;
    m_server_host = state.profile.server_host;
    m_stun_confirmed = false;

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

    {
        std::lock_guard<std::mutex> lk(m_connect_mtx);
        if (m_pending_socket != static_cast<uintptr_t>(INVALID_SOCKET)) {
            m_socket = m_pending_socket;
            m_pending_socket = static_cast<uintptr_t>(INVALID_SOCKET);
            m_connected = m_pending_connected;
            m_connecting = m_pending_connecting;
            m_pending_connected = false;
            m_pending_connecting = false;
            if (m_connected) {
                state.connected = true;
                state.status_banner = "Connected";
                send_login(state);
            }
            return;
        }
    }

    if (m_dns_busy.load()) return;

    const auto now = std::chrono::steady_clock::now();
    if (m_last_attempt.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::seconds>(now - m_last_attempt).count() < 5) {
        return;
    }
    m_last_attempt = now;
    m_dns_busy.store(true);

    if (m_connect_thread.joinable()) {
        m_connect_thread.join();
    }

    const std::string host = state.profile.server_host;
    const int port = state.profile.server_port;
    m_connect_thread = std::thread([this, host, port]() {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        addrinfo* res = nullptr;
        const std::string port_str = std::to_string(port);
        if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) == 0 && res) {
            SOCKET sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
            if (sock != INVALID_SOCKET) {
                int ka = 1;
                setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<const char*>(&ka), sizeof(ka));
                u_long nonblock = 1;
                ioctlsocket(sock, FIONBIO, &nonblock);

                const int rc = ::connect(sock, res->ai_addr, static_cast<int>(res->ai_addrlen));
                if (rc == 0 || WSAGetLastError() == WSAEWOULDBLOCK) {
                    std::lock_guard<std::mutex> lk(m_connect_mtx);
                    if (m_pending_socket != static_cast<uintptr_t>(INVALID_SOCKET)) {
                        closesocket(static_cast<SOCKET>(m_pending_socket));
                    }
                    m_pending_socket = static_cast<uintptr_t>(sock);
                    m_pending_connected = (rc == 0);
                    m_pending_connecting = (rc != 0);
                } else {
                    closesocket(sock);
                }
            }
            freeaddrinfo(res);
        }
        m_dns_busy.store(false);
    });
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

    // Start/maintain dedicated low-jitter UDP ping & STUN worker while in lobby
    const auto now = std::chrono::steady_clock::now();
    if (!m_in_match && !m_my_id.empty()) {
        start_ping_worker();
        int srv_ping = 0;
        {
            std::lock_guard<std::mutex> lk(m_ping_mtx);
            srv_ping = m_self_server_ping_ms;
        }
        if (srv_ping > 0 && (m_last_reported_ping_ms == 0 || std::abs(srv_ping - m_last_reported_ping_ms) >= 2)) {
            m_last_reported_ping_ms = srv_ping;
            send_json_line(nlohmann::json({{"type", "PING_REPORT"}, {"ping", srv_ping}}).dump());
        }
        refresh_player_pings(state);
    }

    // Periodic TCP heartbeat (15s) so CGNAT/NAT never drops idle TCP
    if (m_last_tcp_ping.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::seconds>(now - m_last_tcp_ping).count() >= 15) {
        m_last_tcp_ping = now;
        send_json_line("{\"type\":\"PING\"}");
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

    if (m_recv_buf.size() > 1024 * 1024) {
        m_recv_buf.clear();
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
        const std::string assigned_name = msg.value("name", "");
        {
            std::lock_guard<std::mutex> lk(m_ping_mtx);
            m_my_id = msg.value("id", "");
            const std::string ip = msg.value("ip", "");
            if (!ip.empty()) {
                m_public_ip = ip;
            }
            m_server_udp_port = msg.value("udp_port", 7005);
        }
        if (!assigned_name.empty() && assigned_name != m_self_name) {
            const std::string prev_name = m_self_name;
            m_self_name = assigned_name;
            state.profile.nickname = assigned_name;
            state.chat_messages.push_back({
                hhmm_now(),
                "SYSTEM",
                "Nickname '" + prev_name + "' is in use; connected as '" + assigned_name + "'.",
                true
            });
        }
        state.open_hosts.clear();
        state.live_matches.clear();
        state.chat_messages.push_back({hhmm_now(), "SYSTEM", "Connected to Rollback Lobby.", true});
        state.scroll_chat_to_bottom = true;
        m_last_tcp_ping = std::chrono::steady_clock::now();
        if (!m_in_match) {
            start_ping_worker();
        }
    } else if (type == "NAME_ASSIGNED") {
        const std::string assigned_name = msg.value("name", "");
        if (!assigned_name.empty() && assigned_name != m_self_name) {
            const std::string prev_name = m_self_name;
            m_self_name = assigned_name;
            state.profile.nickname = assigned_name;
            state.chat_messages.push_back({
                hhmm_now(),
                "SYSTEM",
                "Nickname '" + prev_name + "' is in use; renamed to '" + assigned_name + "'.",
                true
            });
            state.scroll_chat_to_bottom = true;
        }
    } else if (type == "PONG") {
        // TCP keepalive reply (server RTT is measured on UDP STUN_PONG without frame jitter)
    } else if (type == "STUN_ACK") {
        std::lock_guard<std::mutex> lk(m_ping_mtx);
        m_stun_confirmed = true;
        const std::string stun_ip = msg.value("stun_ip", "");
        if (!stun_ip.empty()) {
            m_public_ip = stun_ip;
        }
    } else if (type == "PLAYERS" && msg.contains("players") && msg["players"].is_array()) {
        state.players.clear();
        std::vector<PeerTarget> targets;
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
            p.lan_port       = item.value("lan_port", 7000);
            p.channel        = item.value("channel", "");
            p.status         = parse_status(item.value("status", "AVAILABLE"));
            p.is_self        = (p.name == m_self_name);
            if (!p.is_self && !p.p2p_ip.empty()) {
                targets.push_back({p.id, p.p2p_ip, p.p2p_port, p.lan_ip, p.lan_port});
            }
            state.players.push_back(std::move(p));
        }
        {
            std::lock_guard<std::mutex> lk(m_ping_mtx);
            m_peer_targets = std::move(targets);
        }
        refresh_player_pings(state);
    } else if (type == "CHAT") {
        const std::string sender  = msg.value("sender", msg.value("from", "SYSTEM"));
        const std::string text    = msg.value("text", "");
        const std::string channel = msg.value("channel", "");
        if (!text.empty()) {
            if (!channel.empty()) {
                state.channel_chats[channel].push_back({hhmm_now(), sender, text, sender == "SYSTEM"});
                std::string ch_lc = channel;
                for (char& c : ch_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                std::string active_lc = state.channel_lobby_game;
                const size_t dot = active_lc.find_last_of('.');
                if (dot != std::string::npos) active_lc.resize(dot);
                const size_t sl = active_lc.find_last_of("\\/");
                if (sl != std::string::npos) active_lc = active_lc.substr(sl + 1);
                for (char& c : active_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (state.channel_lobby_open && ch_lc == active_lc) {
                    state.scroll_channel_chat = true;
                } else {
                    for (auto& jc : state.joined_channels) {
                        std::string jlc = jc.stem;
                        for (char& c : jlc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (jlc == ch_lc) {
                            jc.unread_count++;
                            break;
                        }
                    }
                }
            } else {
                state.chat_messages.push_back({hhmm_now(), sender, text, sender == "SYSTEM"});
                state.scroll_chat_to_bottom = true;
            }
        }
    } else if (type == "CHANNEL_HISTORY" && msg.contains("messages") && msg["messages"].is_array()) {
        const std::string channel = msg.value("channel", "");
        if (!channel.empty()) {
            auto& log = state.channel_chats[channel];
            if (log.empty()) {
                for (const auto& m : msg["messages"]) {
                    const std::string sender = m.value("sender", "Player");
                    const std::string text   = m.value("text", "");
                    const std::string ts     = m.value("ts", hhmm_now());
                    if (!text.empty()) {
                        log.push_back({ts, sender, text, sender == "SYSTEM"});
                    }
                }
                state.scroll_channel_chat = true;
            }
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
        state.match_room.runahead_frames = std::clamp(
            state.match_room.runahead_frames, 0, std::clamp(state.match_room.delay_frames, 0, 3));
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
        state.match_room.runahead_frames = std::clamp(
            state.match_room.runahead_frames, 0, std::clamp(state.match_room.delay_frames, 0, 3));
    } else if (type == "ROOM_MODE") {
        state.match_room.mode = msg.value("mode", state.match_room.mode);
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
            h.rom_hash     = item.value("rom_hash", "");
            state.open_hosts.push_back(std::move(h));
        }
    } else if (type == "KOTH_ROOMS" && msg.contains("rooms") && msg["rooms"].is_array()) {
        state.koth_rooms.clear();
        for (const auto& item : msg["rooms"]) {
            ui::KothRoomSummary r;
            r.id           = item.value("id", "");
            r.host_id      = item.value("host_id", "");
            r.host_name    = item.value("host_name", "Host");
            r.game         = item.value("game", "");
            r.emulator     = item.value("emulator", "bsnes");
            r.mode         = item.value("mode", "P2P");
            r.delay_frames = item.value("delay", 0);
            r.max_players  = item.value("max_players", 16);
            r.count        = item.value("count", 0);
            r.king_name    = item.value("king_name", "");
            r.win_streak   = item.value("win_streak", 0);
            r.in_match     = item.value("in_match", false);
            r.rom_hash     = item.value("rom_hash", "");
            r.crew_mode    = item.value("crew_mode", false);
            r.team_a_wins  = item.value("team_a_wins", 0);
            r.team_b_wins  = item.value("team_b_wins", 0);
            r.crew_winner  = item.value("crew_winner", "");
            state.koth_rooms.push_back(std::move(r));
        }
    } else if (type == "KOTH_STATE") {
        const bool active = msg.value("active", false);
        if (!active) {
            state.koth_room = ui::KothRoomState{};
        } else {
            const std::string prev_id = state.koth_room.id;
            state.koth_room.active       = true;
            state.koth_room.id           = msg.value("id", "");
            state.koth_room.host_id      = msg.value("host_id", "");
            state.koth_room.game         = msg.value("game", "");
            state.koth_room.emulator     = msg.value("emulator", "bsnes");
            state.koth_room.mode         = msg.value("mode", "P2P");
            state.koth_room.delay_frames = msg.value("delay", 0);
            state.koth_room.max_players  = msg.value("max_players", 16);
            state.koth_room.rom_hash     = msg.value("rom_hash", "");
            state.koth_room.win_streak   = msg.value("win_streak", 0);
            state.koth_room.in_match     = msg.value("in_match", false);
            state.koth_room.crew_mode    = msg.value("crew_mode", false);
            state.koth_room.team_a_wins  = msg.value("team_a_wins", 0);
            state.koth_room.team_b_wins  = msg.value("team_b_wins", 0);
            state.koth_room.crew_winner  = msg.value("crew_winner", "");
            state.koth_room.p1_report    = msg.value("p1_report", "");
            state.koth_room.p2_report    = msg.value("p2_report", "");
            if (prev_id != state.koth_room.id) {
                state.koth_room.chat_messages.clear();
            }
            state.koth_room.members.clear();
            if (msg.contains("members") && msg["members"].is_array()) {
                for (const auto& m : msg["members"]) {
                    ui::KothMember km;
                    km.id         = m.value("id", "");
                    km.name       = m.value("name", "Player");
                    km.country    = m.value("country", "BR");
                    km.avatar_idx = m.value("avatar", 0);
                    km.ping_ms    = m.value("ping_ms", 0);
                    km.status     = m.value("status", "AVAILABLE");
                    km.team       = m.value("team", "");
                    km.eliminated = m.value("eliminated", false);
                    state.koth_room.members.push_back(std::move(km));
                }
            }
        }
    } else if (type == "KOTH_CHAT") {
        const std::string sender = msg.value("sender", "System");
        const std::string text   = msg.value("text", "");
        const bool is_sys        = msg.value("is_system", false);
        if (!text.empty()) {
            state.koth_room.chat_messages.push_back({hhmm_now(), sender, text, is_sys});
            state.koth_room.scroll_to_bottom = true;
        }
    } else if (type == "SPEEDRUN_BOARD" && msg.contains("entries") && msg["entries"].is_array()) {
        state.speedruns_global.clear();
        for (const auto& item : msg["entries"]) {
            ui::SpeedrunEntry e;
            e.id          = item.value("id", "");
            e.game        = item.value("game", "");
            e.category    = item.value("category", "Any%");
            e.runner      = item.value("runner", "Player");
            e.country     = item.value("country", "BR");
            e.time_ms     = item.value("time_ms", static_cast<uint64_t>(0));
            e.recorded_at = item.value("recorded_at", "");
            e.notes       = item.value("notes", "");
            if (!e.game.empty() && e.time_ms > 0) {
                state.speedruns_global.push_back(std::move(e));
            }
        }
    } else if (type == "FEATURED_EVENT") {
        state.featured_event.active   = msg.value("active", true);
        state.featured_event.title    = msg.value("title", "");
        state.featured_event.game     = msg.value("game", "");
        state.featured_event.mode     = msg.value("mode", "KOTH");
        state.featured_event.schedule = msg.value("schedule", "");
        state.featured_event.note     = msg.value("note", "");
    } else if (type == "DM_MSG") {
        const std::string peer = msg.value("peer_name", msg.value("from_name", ""));
        const std::string from = msg.value("from_name", "");
        const std::string text = msg.value("text", "");
        const std::string ts   = msg.value("ts", "--:--");
        if (!peer.empty() && !text.empty()) {
            std::string key = peer;
            for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            auto& thread = state.dm_threads[key];
            if (thread.peer_name.empty()) {
                thread.peer_name = peer;
            }
            thread.messages.push_back({ts, from, text, false});
            if (thread.messages.size() > 150) {
                thread.messages.erase(thread.messages.begin());
            }
            std::string active_key = state.dm_target_name;
            for (char& c : active_key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const bool viewing = (state.active_tab == ui::MainTab::Friends && active_key == key);
            if (!viewing && from != state.profile.nickname) {
                thread.unread_count += 1;
            }
            if (viewing) {
                state.dm_scroll_to_bottom = true;
            }
        }
    } else if (type == "DM_ERROR") {
        const std::string target = msg.value("target_name", "");
        const std::string reason = msg.value("reason", "Player is offline.");
        if (!target.empty()) {
            std::string key = target;
            for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            auto& thread = state.dm_threads[key];
            if (thread.peer_name.empty()) thread.peer_name = target;
            thread.messages.push_back({"--:--", "SYSTEM", reason, true});
            state.dm_scroll_to_bottom = true;
        }
    } else if (type == "INVITE_INCOMING") {
        state.pending_invite.active    = true;
        state.pending_invite.from_id   = msg.value("from_id", "");
        state.pending_invite.from_name = msg.value("from_name", "Player");
        state.pending_invite.game      = msg.value("game", "");
        state.pending_invite.mode      = msg.value("mode", "ROOM");
        state.pending_invite.room_id   = msg.value("room_id", "");
        state.chat_messages.push_back({
            "--:--",
            "INVITE",
            state.pending_invite.from_name + " invited you to play " + state.pending_invite.game + " (" + state.pending_invite.mode + ")!",
            true
        });
        state.scroll_chat_to_bottom = true;
    } else if (type == "RANKINGS_DATA") {
        state.global_rankings.clear();
        state.overall_stats.clear();
        if (msg.contains("overall") && msg["overall"].is_array()) {
            for (const auto& item : msg["overall"]) {
                ui::LobbyState::PlayerRankingEntry e;
                e.name        = item.value("name", "");
                e.wins        = item.value("wins", 0);
                e.losses      = item.value("losses", 0);
                e.streak      = item.value("streak", 0);
                e.best_streak = item.value("best_streak", 0);
                if (!e.name.empty()) {
                    std::string key = e.name;
                    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    state.overall_stats[key] = e;
                    state.global_rankings.push_back(std::move(e));
                }
            }
        }
        state.game_rankings.clear();
        if (msg.contains("games") && msg["games"].is_object()) {
            for (auto it = msg["games"].begin(); it != msg["games"].end(); ++it) {
                if (!it.value().is_array()) continue;
                std::vector<ui::LobbyState::PlayerRankingEntry> list;
                for (const auto& item : it.value()) {
                    ui::LobbyState::PlayerRankingEntry e;
                    e.name        = item.value("name", "");
                    e.wins        = item.value("wins", 0);
                    e.losses      = item.value("losses", 0);
                    e.streak      = item.value("streak", 0);
                    e.best_streak = item.value("best_streak", 0);
                    if (!e.name.empty()) list.push_back(std::move(e));
                }
                if (!list.empty()) {
                    state.game_rankings[it.key()] = std::move(list);
                }
            }
        }
        state.match_history.clear();
        if (msg.contains("history") && msg["history"].is_array()) {
            for (const auto& item : msg["history"]) {
                ui::LobbyState::MatchHistoryEntry h;
                h.timestamp = item.value("timestamp", "");
                h.game      = item.value("game", "");
                h.winner    = item.value("winner", "");
                h.loser     = item.value("loser", "");
                h.mode      = item.value("mode", "ONLINE");
                if (!h.winner.empty() && !h.loser.empty()) {
                    state.match_history.push_back(std::move(h));
                }
            }
        }
    } else if (type == "TOURNEY_LIST" && msg.contains("tournaments") && msg["tournaments"].is_array()) {
        state.tournaments.clear();
        for (const auto& item : msg["tournaments"]) {
            ui::LobbyState::TournamentSummary t;
            t.id           = item.value("id", "");
            t.name         = item.value("name", "");
            t.host_name    = item.value("host_name", "");
            t.game         = item.value("game", "");
            t.mode         = item.value("mode", "P2P");
            t.delay_frames = item.value("delay", 0);
            t.max_players  = item.value("max_players", 8);
            t.count        = item.value("count", 0);
            t.status       = item.value("status", "OPEN");
            t.champion     = item.value("champion", "");
            if (!t.id.empty()) state.tournaments.push_back(std::move(t));
        }
    } else if (type == "TOURNEY_STATE") {
        const bool active = msg.value("active", false);
        state.tournament.active = active;
        if (!active) {
            state.tournament.id.clear();
            state.tournament.players.clear();
            state.tournament.matches.clear();
        } else {
            state.tournament.id           = msg.value("id", "");
            state.tournament.name         = msg.value("name", "");
            state.tournament.host_id      = msg.value("host_id", "");
            state.tournament.host_name    = msg.value("host_name", "");
            state.tournament.game         = msg.value("game", "");
            state.tournament.mode         = msg.value("mode", "P2P");
            state.tournament.delay_frames = msg.value("delay", 0);
            state.tournament.max_players  = msg.value("max_players", 8);
            state.tournament.status       = msg.value("status", "OPEN");
            state.tournament.champion     = msg.value("champion", "");
            state.tournament.players.clear();
            if (msg.contains("players") && msg["players"].is_array()) {
                for (const auto& p : msg["players"]) {
                    if (p.is_string()) state.tournament.players.push_back(p.get<std::string>());
                }
            }
            state.tournament.matches.clear();
            if (msg.contains("matches") && msg["matches"].is_array()) {
                for (const auto& m : msg["matches"]) {
                    ui::LobbyState::TournamentMatch tm;
                    tm.round_idx   = m.value("round_idx", 0);
                    tm.match_idx   = m.value("match_idx", 0);
                    tm.p1          = m.value("p1", "");
                    tm.p2          = m.value("p2", "");
                    tm.winner      = m.value("winner", "");
                    tm.in_progress = m.value("in_progress", false);
                    state.tournament.matches.push_back(std::move(tm));
                }
            }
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
    } else if (type == "SYSTEM") {
        const std::string text = msg.value("text", "");
        if (!text.empty() && m_callbacks.on_system_message) {
            m_callbacks.on_system_message(text);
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
        inc.runahead_frames = std::clamp(msg.value("runahead_frames", 0), 0, std::min(inc.delay_frames, 3));
        inc.rom_hash        = msg.value("rom_hash", "");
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
        info.rom_hash      = msg.value("rom_hash", "");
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

void LobbyClient::send_channel_join(const std::string& channel) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "CHANNEL_JOIN"}, {"channel", channel}}).dump());
}

void LobbyClient::send_chat(const std::string& text) {
    if (!m_connected || text.empty()) return;
    send_json_line(nlohmann::json({{"type", "CHAT"}, {"text", text}}).dump());
}

void LobbyClient::send_channel_chat(const std::string& channel, const std::string& text) {
    if (!m_connected || text.empty()) return;
    nlohmann::json j = {{"type", "CHAT"}, {"text", text}};
    if (!channel.empty()) {
        j["channel"] = channel;
    }
    send_json_line(j.dump());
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
    if (!draft.rom_hash.empty()) {
        msg["rom_hash"] = draft.rom_hash;
    }
    send_json_line(msg.dump());
}

void LobbyClient::send_challenge_response(const ui::IncomingChallenge& inc, bool accept, const std::string& reason) {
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
    if (!reason.empty()) {
        msg["reason"] = reason;
    }
    send_json_line(msg.dump());
}

void LobbyClient::send_host_open(const std::string& game, int delay, const std::string& mode, const std::string& rom_hash) {
    if (!m_connected || game.empty()) return;
    nlohmann::json msg = {
        {"type", "HOST_OPEN"},
        {"emulator", "bsnes"},
        {"game", game},
        {"delay", delay},
        {"mode", mode}
    };
    if (!rom_hash.empty()) {
        msg["rom_hash"] = rom_hash;
    }
    send_json_line(msg.dump());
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

void LobbyClient::send_room_mode(const std::string& mode) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "ROOM_MODE"}, {"mode", mode}}).dump());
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

void LobbyClient::send_match_chat(const std::string& text, const std::string& target_p1) {
    if (!m_connected || text.empty()) return;
    nlohmann::json j = {{"type", "MATCH_CHAT"}, {"text", text}};
    if (!target_p1.empty()) {
        j["p1"] = target_p1;
    }
    send_json_line(j.dump());
}

void LobbyClient::send_spectate_join(const std::string& p1_name) {
    if (!m_connected || p1_name.empty()) return;
    send_json_line(nlohmann::json({{"type", "SPECTATE_JOIN"}, {"p1", p1_name}}).dump());
}

void LobbyClient::send_spectate_leave() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "SPECTATE_LEAVE"}}).dump());
}

void LobbyClient::send_match_finish() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "MATCH_FINISH"}}).dump());
}

void LobbyClient::send_koth_create(const std::string& game, int delay, const std::string& mode, int max_players, const std::string& rom_hash, bool crew_mode) {
    if (!m_connected || game.empty()) return;
    send_json_line(nlohmann::json({
        {"type", "KOTH_CREATE"},
        {"game", game},
        {"emulator", "bsnes"},
        {"delay", delay},
        {"mode", mode},
        {"max_players", max_players},
        {"rom_hash", rom_hash},
        {"crew_mode", crew_mode}
    }).dump());
}

void LobbyClient::send_koth_set_team(const std::string& team, const std::string& target_id) {
    if (!m_connected || (team != "A" && team != "B")) return;
    nlohmann::json j = {{"type", "KOTH_SET_TEAM"}, {"team", team}};
    if (!target_id.empty()) j["target_id"] = target_id;
    send_json_line(j.dump());
}

void LobbyClient::send_koth_crew_reset() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "KOTH_CREW_RESET"}}).dump());
}

void LobbyClient::send_koth_join(const std::string& room_id) {
    if (!m_connected || room_id.empty()) return;
    send_json_line(nlohmann::json({{"type", "KOTH_JOIN"}, {"room_id", room_id}}).dump());
}

void LobbyClient::send_koth_leave() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "KOTH_LEAVE"}}).dump());
}

void LobbyClient::send_koth_skip() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "KOTH_SKIP"}}).dump());
}

void LobbyClient::send_koth_start(int delay_frames) {
    if (!m_connected) return;
    nlohmann::json j = {{"type", "KOTH_START"}};
    if (delay_frames >= 0) j["delay"] = delay_frames;
    send_json_line(j.dump());
}

void LobbyClient::send_koth_report(const std::string& winner, bool host_override) {
    if (!m_connected || winner.empty()) return;
    send_json_line(nlohmann::json({
        {"type", "KOTH_REPORT"},
        {"winner", winner},
        {"override", host_override}
    }).dump());
}

void LobbyClient::send_koth_chat(const std::string& text) {
    if (!m_connected || text.empty()) return;
    send_json_line(nlohmann::json({{"type", "KOTH_CHAT"}, {"text", text}}).dump());
}

void LobbyClient::send_speedrun_submit(const ui::SpeedrunEntry& entry) {
    if (!m_connected || entry.game.empty() || entry.time_ms == 0) return;
    send_json_line(nlohmann::json({
        {"type", "SPEEDRUN_SUBMIT"},
        {"id", entry.id},
        {"game", entry.game},
        {"category", entry.category},
        {"country", entry.country},
        {"time_ms", entry.time_ms},
        {"notes", entry.notes}
    }).dump());
}

void LobbyClient::send_speedrun_list() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "SPEEDRUN_LIST"}}).dump());
}

void LobbyClient::send_dm(const std::string& target_name, const std::string& text) {
    if (!m_connected || target_name.empty() || text.empty()) return;
    send_json_line(nlohmann::json({
        {"type", "DM"},
        {"target_name", target_name},
        {"text", text}
    }).dump());
}

void LobbyClient::send_invite(const std::string& target_name, const std::string& game, const std::string& mode, const std::string& room_id) {
    if (!m_connected || target_name.empty()) return;
    send_json_line(nlohmann::json({
        {"type", "INVITE"},
        {"target_name", target_name},
        {"game", game},
        {"mode", mode},
        {"room_id", room_id}
    }).dump());
}

void LobbyClient::send_rankings_list() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "RANKINGS_LIST"}}).dump());
}

void LobbyClient::send_match_result(const std::string& game, const std::string& winner, const std::string& loser, const std::string& mode) {
    if (!m_connected || winner.empty() || loser.empty()) return;
    send_json_line(nlohmann::json({
        {"type", "MATCH_RESULT"},
        {"game", game},
        {"winner", winner},
        {"loser", loser},
        {"mode", mode}
    }).dump());
}

void LobbyClient::send_tourney_create(const std::string& name, const std::string& game, int max_players, int delay, const std::string& mode) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({
        {"type", "TOURNEY_CREATE"},
        {"name", name},
        {"game", game},
        {"max_players", max_players},
        {"delay", delay},
        {"mode", mode}
    }).dump());
}

void LobbyClient::send_tourney_join(const std::string& room_id) {
    if (!m_connected || room_id.empty()) return;
    send_json_line(nlohmann::json({{"type", "TOURNEY_JOIN"}, {"room_id", room_id}}).dump());
}

void LobbyClient::send_tourney_leave() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "TOURNEY_LEAVE"}}).dump());
}

void LobbyClient::send_tourney_start() {
    if (!m_connected) return;
    send_json_line(nlohmann::json({{"type", "TOURNEY_START"}}).dump());
}

void LobbyClient::send_tourney_start_match(int round_idx, int match_idx) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({
        {"type", "TOURNEY_START_MATCH"},
        {"round_idx", round_idx},
        {"match_idx", match_idx}
    }).dump());
}

void LobbyClient::send_tourney_report(int round_idx, int match_idx, const std::string& winner) {
    if (!m_connected) return;
    send_json_line(nlohmann::json({
        {"type", "TOURNEY_REPORT"},
        {"round_idx", round_idx},
        {"match_idx", match_idx},
        {"winner", winner}
    }).dump());
}

void LobbyClient::start_ping_worker() {
#ifdef _WIN32
    if (!m_wsa_init || m_ping_running.load()) return;
    m_ping_running.store(true);
    m_ping_thread = std::thread(&LobbyClient::ping_worker_loop, this);
#endif
}

void LobbyClient::stop_ping_worker() {
    m_ping_running.store(false);
    if (m_ping_thread.joinable()) {
        m_ping_thread.join();
    }
}

void LobbyClient::refresh_player_pings(ui::LobbyState& state) {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lk(m_ping_mtx);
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

void LobbyClient::ping_worker_loop() {
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        m_ping_running.store(false);
        return;
    }
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);

    // Bind port 7000 exclusively if free; otherwise bind an ephemeral port (no SO_REUSEADDR)
    // so multiple instances on the same PC each get a unique UDP port and receive replies cleanly.
    sockaddr_in local_bind{};
    local_bind.sin_family = AF_INET;
    local_bind.sin_port = htons(7000);
    local_bind.sin_addr.s_addr = INADDR_ANY;
    if (bind(s, reinterpret_cast<sockaddr*>(&local_bind), sizeof(local_bind)) != 0) {
        local_bind.sin_port = 0;
        if (bind(s, reinterpret_cast<sockaddr*>(&local_bind), sizeof(local_bind)) != 0) {
            closesocket(s);
            m_ping_running.store(false);
            return;
        }
    }
    int local_port = 7000;
    {
        sockaddr_in bound_addr{};
        int blen = sizeof(bound_addr);
        if (getsockname(s, reinterpret_cast<sockaddr*>(&bound_addr), &blen) == 0) {
            local_port = ntohs(bound_addr.sin_port);
        }
    }

    std::chrono::steady_clock::time_point last_stun{};
    std::chrono::steady_clock::time_point last_p2p{};

    while (m_ping_running.load()) {
        std::string server_host;
        int server_udp_port = 7005;
        std::string my_id;
        std::string public_ip;
        bool stun_ok = false;
        std::vector<PeerTarget> targets;
        {
            std::lock_guard<std::mutex> lk(m_ping_mtx);
            server_host = m_server_host;
            server_udp_port = m_server_udp_port;
            my_id = m_my_id;
            public_ip = m_public_ip;
            stun_ok = m_stun_confirmed;
            targets = m_peer_targets;
        }

        const auto now = std::chrono::steady_clock::now();
        const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();

        if (!my_id.empty() && !server_host.empty()) {
            const int stun_interval = stun_ok ? 10 : 2;
            if (last_stun.time_since_epoch().count() == 0 ||
                std::chrono::duration_cast<std::chrono::seconds>(now - last_stun).count() >= stun_interval) {
                last_stun = now;
                sockaddr_in srv_addr{};
                if (resolve_udp_endpoint(server_host, server_udp_port, srv_addr)) {
                    const std::string payload = "STUN_PROBE:" + my_id + ":" + std::to_string(local_port) + ":" + std::to_string(now_ms);
                    sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
                           reinterpret_cast<const sockaddr*>(&srv_addr), sizeof(srv_addr));
                }
            }

            if (last_p2p.time_since_epoch().count() == 0 ||
                std::chrono::duration_cast<std::chrono::seconds>(now - last_p2p).count() >= 3) {
                last_p2p = now;
                const std::string payload = "P2P_PING:" + my_id + ":" + std::to_string(now_ms);
                for (const auto& t : targets) {
                    if (t.p2p_ip.empty()) continue;
                    const bool same_public = (!t.lan_ip.empty() && !public_ip.empty() && t.p2p_ip == public_ip);
                    const std::string& target_ip = same_public ? t.lan_ip : t.p2p_ip;
                    const int target_port = same_public
                        ? (t.lan_port > 0 ? t.lan_port : 7000)
                        : (t.p2p_port > 0 ? t.p2p_port : 7000);
                    sockaddr_in peer_addr{};
                    if (resolve_udp_endpoint(target_ip, target_port, peer_addr)) {
                        sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
                               reinterpret_cast<const sockaddr*>(&peer_addr), sizeof(peer_addr));
                    }
                }
            }
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(s, &rfds);
        timeval tv{0, 50000}; // 50ms select wait: zero frame-rate latency inflation
        if (select(0, &rfds, nullptr, nullptr, &tv) > 0 && FD_ISSET(s, &rfds)) {
            char buf[128];
            sockaddr_in from{};
            int from_len = sizeof(from);
            for (;;) {
                const int n = recvfrom(s, buf, sizeof(buf) - 1, 0, reinterpret_cast<sockaddr*>(&from), &from_len);
                if (n <= 0) break;
                const auto recv_now = std::chrono::steady_clock::now();
                const auto recv_ms = std::chrono::duration_cast<std::chrono::milliseconds>(recv_now.time_since_epoch()).count();
                buf[n] = '\0';
                std::string pkt(buf, static_cast<size_t>(n));
                if (pkt.rfind("P2P_PING:", 0) == 0 && !my_id.empty()) {
                    const size_t c2 = pkt.find(':', 9);
                    if (c2 != std::string::npos) {
                        const std::string reply = "P2P_PONG:" + my_id + ":" + pkt.substr(c2 + 1);
                        sendto(s, reply.data(), static_cast<int>(reply.size()), 0,
                               reinterpret_cast<const sockaddr*>(&from), from_len);
                    }
                } else if (pkt.rfind("P2P_PONG:", 0) == 0) {
                    const size_t c2 = pkt.find(':', 9);
                    if (c2 != std::string::npos) {
                        const std::string peer_id = pkt.substr(9, c2 - 9);
                        try {
                            const int64_t sent_ms = std::stoll(pkt.substr(c2 + 1));
                            const int rtt = static_cast<int>(std::clamp<int64_t>(recv_ms - sent_ms, 1, 999));
                            std::lock_guard<std::mutex> lk(m_ping_mtx);
                            auto& ps = m_peer_pings[peer_id];
                            ps.direct_ping_ms = (ps.direct_ping_ms == 0) ? rtt : ((ps.direct_ping_ms * 2 + rtt) / 3);
                            ps.last_direct_pong = recv_now;
                        } catch (...) {
                        }
                    }
                } else if (pkt.rfind("STUN_PONG:", 0) == 0) {
                    try {
                        const int64_t sent_ms = std::stoll(pkt.substr(10));
                        const int rtt = static_cast<int>(std::clamp<int64_t>(recv_ms - sent_ms, 1, 999));
                        std::lock_guard<std::mutex> lk(m_ping_mtx);
                        m_self_server_ping_ms = (m_self_server_ping_ms == 0)
                            ? rtt
                            : ((m_self_server_ping_ms * 2 + rtt) / 3);
                    } catch (...) {
                    }
                }
                from_len = sizeof(from);
            }
        }
    }

    closesocket(s);
#endif
}

void LobbyClient::send_stun_probe(const ui::LobbyState& state) {
    (void)state;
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
        const int count = (mode == "RELAY") ? 3 : 8;
        for (int i = 0; i < count; ++i) {
            sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
                   reinterpret_cast<const sockaddr*>(&peer_addr), sizeof(peer_addr));
            if (i + 1 < count) Sleep(10);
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
    const char* ptr = payload.data();
    int remaining = static_cast<int>(payload.size());
    int retries = 0;
    while (remaining > 0) {
        const int sent = send(static_cast<SOCKET>(m_socket), ptr, remaining, 0);
        if (sent > 0) {
            ptr += sent;
            remaining -= sent;
            retries = 0;
        } else if (sent == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK && retries < 20) {
            Sleep(5);
            ++retries;
        } else {
            break;
        }
    }
#else
    (void)json_str;
#endif
}

} // namespace client::netcode
