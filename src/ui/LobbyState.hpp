#pragma once

#include <chrono>
#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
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
    LiveSpectate,       // Modal 10: Live match spectator viewer
    QuickGuide          // Modal 11: Quick start guide & shortcuts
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
    std::string channel;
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
    std::string file_path;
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
    int voice_ptt_vk = 'V';
    float voice_volume = 1.0f;
    std::string voice_input_device;
    std::string voice_output_device;
    std::vector<std::string> friends;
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

enum class MainTab {
    Lobby = 0,
    Channels,
    Speedrun,
    Koth,
    Translated,
    Friends,
    Rankings,
    Tournaments
};

struct KothRoomSummary {
    std::string id;
    std::string host_id;
    std::string host_name;
    std::string game;
    std::string emulator = "bsnes";
    std::string mode = "P2P";
    int delay_frames = 0;
    int max_players = 16;
    int count = 0;
    std::string king_name;
    int win_streak = 0;
    bool in_match = false;
    std::string rom_hash;
    bool crew_mode = false;
    int team_a_wins = 0;
    int team_b_wins = 0;
    std::string crew_winner;
};

struct KothMember {
    std::string id;
    std::string name;
    std::string country = "BR";
    int avatar_idx = 0;
    int ping_ms = 0;
    std::string status = "AVAILABLE";
    std::string team;
    bool eliminated = false;
};

struct KothRoomState {
    bool active = false;
    std::string id;
    std::string host_id;
    std::string game;
    std::string emulator = "bsnes";
    std::string mode = "P2P";
    int delay_frames = 0;
    int max_players = 16;
    std::string rom_hash;
    int win_streak = 0;
    bool in_match = false;
    bool crew_mode = false;
    int team_a_wins = 0;
    int team_b_wins = 0;
    std::string crew_winner;
    std::string p1_report;
    std::string p2_report;
    std::vector<KothMember> members;
    std::vector<ChatMessage> chat_messages;
    char chat_input[256] = {};
    bool scroll_to_bottom = false;
};

struct SpeedrunEntry {
    std::string id;
    std::string game;
    std::string category = "Any%";
    std::string runner;
    std::string country = "BR";
    uint64_t time_ms = 0;
    std::string recorded_at;
    std::string notes;
};

struct SpeedrunTimerState {
    bool running = false;
    uint64_t accumulated_ms = 0;
    std::chrono::steady_clock::time_point started_at{};
    std::vector<uint64_t> splits_ms;

    uint64_t elapsed_ms() const {
        if (!running) {
            return accumulated_ms;
        }
        const auto now = std::chrono::steady_clock::now();
        const auto delta = std::chrono::duration_cast<std::chrono::milliseconds>(now - started_at).count();
        return accumulated_ms + (delta > 0 ? static_cast<uint64_t>(delta) : 0ULL);
    }

    void start() {
        if (!running) {
            started_at = std::chrono::steady_clock::now();
            running = true;
        }
    }

    void pause() {
        if (running) {
            accumulated_ms = elapsed_ms();
            running = false;
        }
    }

    void reset() {
        running = false;
        accumulated_ms = 0;
        splits_ms.clear();
    }

    void split() {
        if (running) {
            splits_ms.push_back(elapsed_ms());
        }
    }
};

struct LobbyState {
    bool connected = false;
    std::string current_room = "SNES (bsnes) - Main Lobby";
    std::string status_banner = "Preview Mode";
    MainTab active_tab = MainTab::Channels;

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

    // Local Speedrun MVP state
    std::vector<SpeedrunEntry> speedruns;
    std::vector<SpeedrunEntry> speedruns_global;
    int speedrun_board_scope = 1; // 0: Local, 1: Global (online best per player)
    SpeedrunTimerState speedrun_timer;
    bool speedrun_auto_start = true;
    int speedrun_category_idx = 0; // 0: Any%, 1: 100%, 2: Warpless, 3: All Stages, 4: Custom
    char speedrun_custom_category[64] = {};
    char speedrun_game_filter[128] = {};
    int speedrun_cat_filter_idx = 0; // 0: All, 1: Any%, 2: 100%, 3: Warpless, 4: All Stages
    char speedrun_manual_time[32] = {};
    char speedrun_notes[128] = {};
    std::string speedrun_feedback;
    bool speedrun_feedback_error = false;
    std::string speedrun_active_game;
    bool speedrun_save_prompt_open = false;
    std::string speedrun_save_prompt_game;
    uint64_t speedrun_save_prompt_ms = 0;

    // Launch Mode prompt (Offline vs Speedrun) when opening a ROM from the Lobby
    bool launch_mode_prompt_open = false;
    std::string launch_mode_rom_path;
    std::string launch_mode_game_name;

    // In-room / in-match / spectator UDP voice chat state
    struct VoiceChatState {
        bool active = false;
        bool mic_muted = false;
        bool deafened = false;
        bool transmitting = false;
        float volume = 1.0f;
        float mic_level = 0.0f;
        std::string room_label;
        int peer_count = 0;
        std::vector<std::string> speakers;
    };
    VoiceChatState voice;

    // King of the Hill (KOTH) Online Arcade state
    std::vector<KothRoomSummary> koth_rooms;
    KothRoomState koth_room;
    int koth_create_delay = 0;
    int koth_create_mode_idx = 0; // 0: P2P, 1: RELAY
    int koth_create_max_players = 16;
    int koth_create_format_idx = 0; // 0: KOTH (Queue), 1: Crew Battle (A vs B)

    // Fightcade 2-inspired Game Channels browser state
    struct JoinedChannel {
        std::string game;
        std::string rom_path;
        std::string stem;
        int unread_count = 0;
    };
    char channel_search[128] = {};
    int channel_filter_mode = 0; // 0: All, 1: Active now, 2: Ranked Speedrun
    bool channel_lobby_open = false;
    std::string channel_lobby_game;
    std::string channel_lobby_rom_path;
    std::vector<JoinedChannel> joined_channels;
    std::unordered_map<std::string, std::vector<ChatMessage>> channel_chats;
    char channel_chat_input[512] = {};
    bool scroll_channel_chat = false;

    // Featured Arena Event ("Jogo em Destaque")
    struct FeaturedEvent {
        bool active = false;
        std::string title;
        std::string game;
        std::string mode;     // "KOTH" | "COOP" | "VERSUS" | "SPEEDRUN" | "TRANSLATED"
        std::string schedule; // e.g. "Hoje • 20:00 BRT"
        std::string note;
    };
    FeaturedEvent featured_event;

    // Friends, Direct Messages (DM) & 1-Click Invites
    struct DirectMessageThread {
        std::string peer_name;
        int unread_count = 0;
        std::vector<ChatMessage> messages;
    };
    struct PendingInvite {
        bool active = false;
        std::string from_id;
        std::string from_name;
        std::string game;
        std::string mode;    // "ROOM" | "KOTH" | "CHANNEL"
        std::string room_id;
    };
    std::string dm_target_name;
    char dm_input[256] = {};
    bool dm_scroll_to_bottom = false;
    std::unordered_map<std::string, DirectMessageThread> dm_threads;
    PendingInvite pending_invite;

    // Winrate, Match History & Rankings per game
    struct PlayerRankingEntry {
        std::string name;
        int wins = 0;
        int losses = 0;
        int streak = 0;
        int best_streak = 0;
    };
    struct MatchHistoryEntry {
        std::string timestamp;
        std::string game;
        std::string winner;
        std::string loser;
        std::string mode; // "ONLINE" | "KOTH"
    };
    std::unordered_map<std::string, PlayerRankingEntry> overall_stats; // key: lowercase name
    std::vector<PlayerRankingEntry> global_rankings;
    std::unordered_map<std::string, std::vector<PlayerRankingEntry>> game_rankings; // key: game name
    std::vector<MatchHistoryEntry> match_history;
    char rankings_game_filter[128] = {};

    // Post-match 1v1 result report banner (feeds Rankings)
    struct PostMatchReport {
        bool active = false;
        std::string opponent;
        std::string game;
        bool was_koth = false;
    };
    PostMatchReport post_match_report;

    // Tournaments / Single-Elimination Brackets (4, 8, 16 players)
    struct TournamentMatch {
        int round_idx = 0;
        int match_idx = 0;
        std::string p1;
        std::string p2;
        std::string winner;
        bool in_progress = false;
    };
    struct TournamentSummary {
        std::string id;
        std::string name;
        std::string host_name;
        std::string game;
        std::string mode = "P2P";
        int delay_frames = 0;
        int max_players = 8;
        int count = 0;
        std::string status = "OPEN"; // "OPEN" | "RUNNING" | "FINISHED"
        std::string champion;
    };
    struct TournamentState {
        bool active = false;
        std::string id;
        std::string name;
        std::string host_id;
        std::string host_name;
        std::string game;
        std::string mode = "P2P";
        int delay_frames = 0;
        int max_players = 8;
        std::string status = "OPEN";
        std::string champion;
        std::vector<std::string> players;
        std::vector<TournamentMatch> matches;
    };
    std::vector<TournamentSummary> tournaments;
    TournamentState tournament;
    char tourney_create_name[64] = {};
    char tourney_create_game[128] = {};
    int tourney_create_max_idx = 1; // 0: 4, 1: 8, 2: 16
    int tourney_create_delay = 0;
    int tourney_create_mode_idx = 0; // 0: P2P, 1: RELAY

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
