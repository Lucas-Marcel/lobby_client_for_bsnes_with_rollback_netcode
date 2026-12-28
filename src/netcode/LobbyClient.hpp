#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "ui/LobbyState.hpp"

namespace client::netcode {

struct MatchStartInfo {
    std::string role = "HOST"; // "HOST" or "JOIN"
    std::string mode = "P2P";
    std::string opponent_name;
    std::string opponent_ip;
    int local_port = 7000;
    int remote_port = 7001;
    int delay = 2;
    int format = 2;
    std::string emulator = "mame";
    std::string game;
    std::string rom_hash;
};

struct LobbyClientCallbacks {
    std::function<void(const ui::IncomingChallenge&)> on_incoming_challenge;
    std::function<void(const MatchStartInfo&)> on_match_start;
    std::function<void(const std::string&)> on_system_message;
    std::function<void(const std::string&, const std::string&)> on_match_chat;
    std::function<void(const std::string&, const std::string&)> on_opponent_disconnected;
};

/// Non-blocking newline-delimited TCP JSON client for lobby_server.py (port 7077).
/// Automatically connects and retries in the background without blocking the UI.
class LobbyClient {
public:
    LobbyClient();
    ~LobbyClient();

    LobbyClient(const LobbyClient&) = delete;
    LobbyClient& operator=(const LobbyClient&) = delete;

    void set_callbacks(LobbyClientCallbacks callbacks);

    /// Polls socket I/O, auto-connects/reconnects, and updates `state`.
    void poll(ui::LobbyState& state);

    void disconnect(ui::LobbyState& state);

    void send_chat(const std::string& text);
    void send_channel_chat(const std::string& channel, const std::string& text);
    void send_channel_join(const std::string& channel);
    void send_challenge(const ui::ChallengeDraft& draft);
    void send_challenge_response(const ui::IncomingChallenge& inc, bool accept, const std::string& reason = "");
    void send_host_open(const std::string& game, int delay, const std::string& mode = "P2P", const std::string& rom_hash = "");
    void send_host_cancel();
    void send_host_join(const std::string& host_id);
    void send_room_chat(const std::string& text);
    void send_room_start(int delay_frames = -1);
    void send_room_delay(int delay_frames);
    void send_room_mode(const std::string& mode);
    void send_room_leave();
    void send_status(bool available);
    void send_avatar(int avatar_idx);
    void send_profile_update(const ui::LobbyState& state);
    void send_match_chat(const std::string& text, const std::string& target_p1 = "");
    void send_spectate_join(const std::string& p1_name);
    void send_spectate_leave();
    void send_match_finish();
    void send_koth_create(const std::string& game, int delay, const std::string& mode, int max_players, const std::string& rom_hash = "", bool crew_mode = false);
    void send_koth_join(const std::string& room_id);
    void send_koth_leave();
    void send_koth_skip();
    void send_koth_set_team(const std::string& team, const std::string& target_id = "");
    void send_koth_crew_reset();
    void send_koth_start(int delay_frames = -1);
    void send_koth_report(const std::string& winner, bool host_override = false);
    void send_koth_chat(const std::string& text);
    void send_speedrun_submit(const ui::SpeedrunEntry& entry);
    void send_speedrun_list();
    void send_dm(const std::string& target_name, const std::string& text);
    void send_invite(const std::string& target_name, const std::string& game, const std::string& mode, const std::string& room_id = "");
    void send_rankings_list();
    void send_match_result(const std::string& game, const std::string& winner, const std::string& loser, const std::string& mode = "ONLINE");
    void send_tourney_create(const std::string& name, const std::string& game, int max_players, int delay, const std::string& mode);
    void send_tourney_join(const std::string& room_id);
    void send_tourney_leave();
    void send_tourney_start();
    void send_tourney_start_match(int round_idx, int match_idx);
    void send_tourney_report(int round_idx, int match_idx, const std::string& winner);

    /// Sends a UDP STUN_PROBE:<id> packet to the lobby server's UDP port (7000)
    /// so the server learns our NAT-mapped public IP and port.
    void send_stun_probe(const ui::LobbyState& state);

    /// Pre-punches the UDP NAT pinhole (or registers with the UDP relay) from
    /// `local_port` toward `remote_ip:remote_port` before launching the emulator.
    static void punch_peer(
        int local_port,
        const std::string& remote_ip,
        int remote_port,
        const std::string& mode,
        bool is_host
    );

    void set_in_match(bool in_match);
    bool is_connected() const { return m_connected; }
    bool is_stun_confirmed() const { return m_stun_confirmed.load(); }

private:
    void try_connect(ui::LobbyState& state);
    void send_login(const ui::LobbyState& state);
    void handle_line(const std::string& line, ui::LobbyState& state);
    void send_json_line(const std::string& json_str);
    void start_ping_worker();
    void stop_ping_worker();
    void ping_worker_loop();
    void refresh_player_pings(ui::LobbyState& state);

    struct PeerPingState {
        int direct_ping_ms = 0;
        std::chrono::steady_clock::time_point last_direct_pong{};
    };

    struct PeerTarget {
        std::string id;
        std::string p2p_ip;
        int p2p_port = 7000;
        std::string lan_ip;
        int lan_port = 7000;
    };

    uintptr_t m_socket = ~static_cast<uintptr_t>(0);
    bool m_wsa_init = false;
    bool m_connected = false;
    bool m_connecting = false;
    std::atomic<bool> m_stun_confirmed{false};
    bool m_in_match = false;
    int m_self_server_ping_ms = 0;
    int m_last_reported_ping_ms = 0;
    std::string m_self_name;
    std::string m_my_id;
    std::string m_public_ip;
    std::string m_server_host;
    int m_server_udp_port = 7005;
    std::string m_recv_buf;
    std::chrono::steady_clock::time_point m_last_attempt{};
    std::chrono::steady_clock::time_point m_last_tcp_ping{};
    std::atomic<bool> m_ping_running{false};
    std::thread m_ping_thread;
    std::mutex m_ping_mtx;
    std::atomic<bool> m_dns_busy{false};
    std::thread m_connect_thread;
    std::mutex m_connect_mtx;
    uintptr_t m_pending_socket = ~static_cast<uintptr_t>(0);
    bool m_pending_connected = false;
    bool m_pending_connecting = false;
    std::vector<PeerTarget> m_peer_targets;
    std::unordered_map<std::string, PeerPingState> m_peer_pings;
    LobbyClientCallbacks m_callbacks;
};

} // namespace client::netcode
