#pragma once

#include <chrono>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace client::ui {

enum class PlayerStatus {
    Available,
    Playing,
    Away
};

enum class ModalType {
    None = 0,
    Settings,           // Modal 1
    ChallengePlayer,    // Modal 2
    IncomingChallenge,  // Modal 3
    ControllerConfig,   // Modal 4
    PlayerProfile,      // Modal 5
    AutoUpdater,        // Modal 6
    ReplaysBrowser,     // Modal 7
    PlayOffline,        // Modal 8: Emulator + ROM offline launcher
    HostMatch,          // Modal 9: Host match configuration
    LiveSpectate        // Modal 10: Live match spectator viewer
};

struct PlayerInfo {
    std::string id;
    std::string name;
    std::string country = "BR";
    int avatar_idx = 0; // 0..21
    PlayerStatus status = PlayerStatus::Available;
    int ping_ms = 0;
    int server_ping_ms = 0;
    std::string p2p_ip;
    int p2p_port = 7000;
    std::string lan_ip;
    int lan_port = 7000;
    bool is_self = false;
    std::string emulator = "MAME";
    std::string game = "umk3";
};

struct ChatMessage {
    std::string timestamp;
    std::string sender;
    std::string text;
    bool is_system = false;
};

struct LiveMatch {
    std::string id;
    std::string p1_name;
    std::string p2_name;
    std::string p1_country = "US";
    std::string p2_country = "US";
    std::string emulator;
    std::string game;
    std::string format = "FT2";
    int spectators = 0;
};

struct ReplayEntry {
    std::string id;
    std::string timestamp;
    std::string p1_name;
    std::string p2_name;
    int p1_score = 0;
    int p2_score = 0;
    std::string emulator;
    std::string game;
    std::string format = "FT2";
    uint32_t total_frames = 0;
};

struct ChallengeDraft {
    std::string target_player_id;
    std::string target_player_name;
    int emulator_idx = 0;
    std::string emulator_id = "bsnes";
    std::string game_name;
    std::string rom_path;
    int format_idx = 0;   // 0: FT2, 1: FT3
    int mode_idx = 0;     // 0: P2P, 1: RELAY
    int delay_frames = 0; // 0..7
    int runahead_frames = 0; // 0..min(delay_frames, 3)
    std::string rom_hash;
};

struct HostDraft {
    std::string game_name;
    std::string rom_path;
    int delay_frames = 0;    // 0..7
    int rollback_frames = 8; // 1..12
    int mode_idx = 0;        // 0: P2P, 1: RELAY
    int format_idx = 0;      // 0: FT2, 1: FT3, 2: Free Play
    int local_port = 7000;
};

struct IncomingChallenge {
    std::string from_id;
    std::string challenger_name;
    std::string emulator = "bsnes";
    std::string game = "umk3";
    std::string format = "FT2";
    int format_num = 2;
    std::string mode = "P2P";
    int delay_frames = 0;
    int runahead_frames = 0; // 0..min(delay_frames, 3)
    std::string rom_hash;
};

struct UserProfile {
    std::string nickname = "PlayerOne";
    std::string country = "BR";
    int avatar_idx = 0;        // 0..21
    bool available = true;
    int theme_idx = 0;         // 0..5
    bool challenge_sound = true;
    int language_idx = 0;      // 0: en, 1: es, 2: pt
    std::string server_host = "127.0.0.1";
    int server_port = 7078;
    int default_room_idx = 0;
    int default_delay = 0;
    bool vsync = true;
};

struct HostedRoom {
    std::string host_id;
    std::string host_name;
    std::string game;
    int delay_frames = 0;
    bool is_self = false;
    std::string rom_hash;
};

struct MatchRoomState {
    bool active = false;
    bool is_host = true;
    std::string host_id;
    std::string host_name;
    std::string guest_id;
    std::string guest_name;
    std::string game;
    std::string mode = "P2P";
    int delay_frames = 0;
    int runahead_frames = 0; // 0..min(delay_frames, 3)
    std::vector<ChatMessage> chat_messages;
    char chat_input[256] = {};
    bool scroll_to_bottom = false;
};

struct LobbyState {
    bool connected = false;
    std::string current_room = "SNES (bsnes) - Main Lobby";
    std::string status_banner = "Preview Mode";

    UserProfile profile;
    ModalType active_modal = ModalType::None;

    ChallengeDraft challenge_draft;
    HostDraft host_draft;
    IncomingChallenge incoming_challenge;

    struct SpectateState {
        std::string p1_name;
        std::string p2_name;
        std::string game;
        int spectator_count = 0;
        int width = 0;
        int height = 0;
        void* texture = nullptr; // SDL_Texture*
        std::string status = "Connecting to live stream...";
    } spectate;

    std::vector<PlayerInfo> players;
    std::vector<ChatMessage> chat_messages;
    std::vector<HostedRoom> open_hosts;
    std::vector<LiveMatch> live_matches;
    std::vector<ReplayEntry> replays;
    MatchRoomState match_room;

    int carousel_offset = 0;
    int selected_rom_idx = 0;
    bool show_rom_search = false;
    char rom_search[128] = {};
    bool is_hosting = false;
    std::string hosted_game;

    char chat_input[512] = {};
    bool scroll_chat_to_bottom = false;

    bool rompack_configured = false;
    bool rompack_busy = false;
    std::string rompack_status;
    int rompack_sync_rev = 0;

    static LobbyState create_preview_state() {
        LobbyState s;
        std::random_device rd;
        const auto ticks = static_cast<uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count()
        );
        std::mt19937 rng(static_cast<uint32_t>(rd() ^ (ticks & 0xFFFFFFFFu) ^ (ticks >> 32)));
        std::uniform_int_distribution<int> dist(1000, 9999);
        s.profile.nickname = "Player_" + std::to_string(dist(rng));
        s.status_banner = "Connecting...";
        s.chat_messages = {
            {"--:--", "SYSTEM", "Connecting to Rollback Lobby server...", true}
        };
        return s;
    }
};

} // namespace client::ui
