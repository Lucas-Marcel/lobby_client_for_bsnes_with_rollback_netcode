#include "app/Application.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <iostream>

#include <nlohmann/json.hpp>

#include "core/AppVersion.hpp"
#include "ui/LobbyView.hpp"
#include "ui/Modals.hpp"
#include "ui/Theme.hpp"

namespace client {

namespace {

void apply_non_maximized_4_3(SDL_Window* win) {
    int disp_idx = SDL_GetWindowDisplayIndex(win);
    if (disp_idx < 0) disp_idx = 0;
    SDL_Rect usable{};
    if (SDL_GetDisplayUsableBounds(disp_idx, &usable) != 0) return;

    int top = 0, left = 0, bottom = 0, right = 0;
    SDL_GetWindowBordersSize(win, &top, &left, &bottom, &right);

    const int avail_h = std::max(480, usable.h - top - bottom);
    const int avail_w = std::max(640, usable.w - left - right);
    int target_h = avail_h;
    int target_w = (target_h * 4) / 3;
    if (target_w > avail_w) {
        target_w = avail_w;
        target_h = (target_w * 3) / 4;
    }
    SDL_SetWindowSize(win, target_w, target_h);
    SDL_SetWindowPosition(
        win,
        usable.x + (usable.w - (target_w + left + right)) / 2 + left,
        usable.y + top
    );
}

std::string current_hhmm() {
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

std::filesystem::path profile_json_path() {
#ifdef _WIN32
    char exe_buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameA(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(exe_buf).parent_path() / "profile.json";
    }
#endif
    return std::filesystem::path("profile.json");
}

void load_persisted_profile(ui::LobbyState& lobby) {
    std::ifstream ifs(profile_json_path());
    if (!ifs.is_open()) return;
    try {
        nlohmann::json j;
        ifs >> j;
        if (!j.is_object()) return;
        const std::string nick = j.value("nickname", "");
        if (!nick.empty()) {
            lobby.profile.nickname = nick.substr(0, 16);
            for (auto& p : lobby.players) {
                if (p.is_self) {
                    p.name = lobby.profile.nickname;
                    break;
                }
            }
        }
        lobby.profile.theme_idx = std::clamp(j.value("theme_idx", lobby.profile.theme_idx), 0, 5);
        lobby.profile.avatar_idx = j.value("avatar_idx", lobby.profile.avatar_idx);
        lobby.profile.available = j.value("available", lobby.profile.available);
        lobby.profile.challenge_sound = j.value("challenge_sound", lobby.profile.challenge_sound);
        lobby.profile.default_delay = std::clamp(j.value("default_delay", lobby.profile.default_delay), 0, 8);
    } catch (...) {
    }
}

void save_persisted_profile(const ui::UserProfile& profile) {
    try {
        const auto p = profile_json_path();
        std::error_code ec;
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path(), ec);
        }
        nlohmann::json j = {
            {"nickname", profile.nickname},
            {"theme_idx", profile.theme_idx},
            {"avatar_idx", profile.avatar_idx},
            {"available", profile.available},
            {"challenge_sound", profile.challenge_sound},
            {"default_delay", profile.default_delay}
        };
        std::ofstream ofs(p, std::ios::trunc);
        if (ofs.is_open()) {
            ofs << j.dump(2) << '\n';
        }
    } catch (...) {
    }
}

} // namespace

Application::Application()
    : m_lobby(ui::LobbyState::create_preview_state())
    , m_core(std::make_unique<CoreHost>())
    , m_netcode(std::make_unique<RollbackSession>()) {}

Application::~Application() {
    close_chat_bridge();
    if (m_netcode) {
        m_netcode->stop();
    }
    if (m_core) {
        m_core->unload();
    }
    if (m_audio_device != 0) {
        SDL_CloseAudioDevice(m_audio_device);
        m_audio_device = 0;
    }
    if (m_challenge_wav_buf) {
        SDL_FreeWAV(m_challenge_wav_buf);
        m_challenge_wav_buf = nullptr;
    }
    if (m_imgui_initialized) {
        m_textures.shutdown();
        ImGui_ImplSDLRenderer2_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
        m_imgui_initialized = false;
    }
    if (m_renderer) {
        SDL_DestroyRenderer(m_renderer);
        m_renderer = nullptr;
    }
    if (m_window) {
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
    SDL_Quit();
}

bool Application::init(const std::string& title, int width, int height) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        std::cerr << "[Application] SDL_Init failed: " << SDL_GetError() << '\n';
        return false;
    }

    m_window = SDL_CreateWindow(
        title.c_str(),
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        width,
        height,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_HIDDEN
    );
    if (!m_window) {
        std::cerr << "[Application] SDL_CreateWindow failed: " << SDL_GetError() << '\n';
        return false;
    }
    std::cout << "[Application] v" << ROLLBACK_CLIENT_APP_VERSION << " (rev " << ROLLBACK_CLIENT_BUILD_REV << ")\n";

    m_renderer = SDL_CreateRenderer(
        m_window,
        -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
    );
    if (!m_renderer) {
        std::cerr << "[Application] SDL_CreateRenderer failed: " << SDL_GetError() << '\n';
        return false;
    }

    // Load optional challenge alert sound
    SDL_AudioSpec wav_spec{};
    if (SDL_LoadWAV("assets/sounds/challenge.wav", &wav_spec, &m_challenge_wav_buf, &m_challenge_wav_len) != nullptr) {
        m_audio_device = SDL_OpenAudioDevice(nullptr, 0, &wav_spec, nullptr, 0);
        if (m_audio_device != 0) {
            SDL_PauseAudioDevice(m_audio_device, 0);
        }
    }

    // Initialize Dear ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = nullptr; // Avoid cluttering working directory with imgui.ini
    if (!io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 21.0f)) {
        io.FontGlobalScale = 1.6f;
    }

    load_persisted_profile(m_lobby);
    ui::apply_imgui_theme(ui::get_theme(m_lobby.profile.theme_idx));

    ImGui_ImplSDL2_InitForSDLRenderer(m_window, m_renderer);
    ImGui_ImplSDLRenderer2_Init(m_renderer);
    m_imgui_initialized = true;

    m_textures.init(m_renderer);
    m_emulators.load("emulators.json");
    {
        auto read_server_host = [&](const std::filesystem::path& p) -> bool {
            std::ifstream ifs(p);
            if (!ifs.is_open()) return false;
            std::string line;
            if (std::getline(ifs, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
                    line.pop_back();
                }
                if (!line.empty()) {
                    m_lobby.profile.server_host = line;
                    return true;
                }
            }
            return false;
        };
        if (!read_server_host("server_host.txt")) {
#ifdef _WIN32
            char exe_buf[MAX_PATH]{};
            const DWORD len = GetModuleFileNameA(nullptr, exe_buf, MAX_PATH);
            if (len > 0 && len < MAX_PATH) {
                read_server_host(std::filesystem::path(exe_buf).parent_path() / "server_host.txt");
            }
#endif
        }
    }

    netcode::LobbyClientCallbacks net_cb;
    net_cb.on_incoming_challenge = [this](const ui::IncomingChallenge& /*inc*/) {
        if (!m_updater.verify_latest_build(m_lobby.profile.server_host)) {
            m_update_prompted = true;
            m_lobby.active_modal = ui::ModalType::AutoUpdater;
            play_challenge_sound();
            return;
        }
        m_lobby.active_modal = ui::ModalType::IncomingChallenge;
        play_challenge_sound();
    };
    net_cb.on_system_message = [this](const std::string& msg) {
        push_system_chat(msg);
    };
    net_cb.on_match_chat = [this](const std::string& sender, const std::string& text) {
#ifdef _WIN32
        if (m_chat_bridge_sock != static_cast<uintptr_t>(INVALID_SOCKET)) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(static_cast<u_short>(m_chat_bsnes_port));
            inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);
            const std::string line = sender + ": " + text;
            sendto(
                static_cast<SOCKET>(m_chat_bridge_sock),
                line.data(),
                static_cast<int>(line.size()),
                0,
                reinterpret_cast<const sockaddr*>(&dst),
                sizeof(dst)
            );
        }
#else
        (void)sender;
        (void)text;
#endif
    };
    net_cb.on_opponent_disconnected = [this](const std::string& /*opp_name*/, const std::string& reason) {
        m_opponent_already_disconnected = true;
#ifdef _WIN32
        if (m_chat_bridge_sock != static_cast<uintptr_t>(INVALID_SOCKET)) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(static_cast<u_short>(m_chat_bsnes_port));
            inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);
            const std::string line = "SYS_DISCONNECT:" + reason;
            sendto(
                static_cast<SOCKET>(m_chat_bridge_sock),
                line.data(),
                static_cast<int>(line.size()),
                0,
                reinterpret_cast<const sockaddr*>(&dst),
                sizeof(dst)
            );
        }
#else
        (void)reason;
#endif
    };
    net_cb.on_match_start = [this](const netcode::MatchStartInfo& info) {
        const auto* cfg = m_emulators.find_by_id(info.emulator);
        if (!cfg) {
            push_system_chat("Cannot launch match: emulator '" + info.emulator + "' is not configured.");
            return;
        }
        std::string rom_err;
        if (!m_emulators.is_rom_compatible(*cfg, info.game, &rom_err)) {
            push_system_chat("Cannot launch match (" + info.game + "): " + rom_err);
            return;
        }
        core::NetplayLaunchParams params;
        params.is_host = (info.role == "HOST");
        params.rom_path = m_emulators.find_rom_for_game(*cfg, info.game);
        params.remote_ip = info.opponent_ip;
        params.local_port = info.local_port;
        params.remote_port = info.remote_port;
        params.delay_frames = info.delay;
        params.format = info.format;
        params.mode = info.mode;
        if (params.is_host) {
            params.p1_name = m_lobby.profile.nickname;
            params.p2_name = info.opponent_name;
        } else {
            params.p1_name = info.opponent_name;
            params.p2_name = m_lobby.profile.nickname;
        }

        // Pre-punch NAT pinhole / register with UDP relay before spawning the emulator
        netcode::LobbyClient::punch_peer(
            info.local_port,
            info.opponent_ip,
            info.remote_port,
            info.mode,
            params.is_host
        );

        std::string err;
        if (m_emulators.launch_netplay(*cfg, params, err, &m_active_emu_process)) {
            m_lobby.is_hosting = false;
            m_lobby.hosted_game.clear();
            m_lobby.match_room = ui::MatchRoomState{};
            m_opponent_already_disconnected = false;
            m_lobby_client.set_in_match(true);
            open_chat_bridge(info.local_port);
            push_system_chat(
                "Match started [" + info.mode + "] (" + cfg->name + " • " +
                info.role + " vs " + info.opponent_name + " @ " +
                info.opponent_ip + ":" + std::to_string(info.remote_port) + ")."
            );
        } else {
            push_system_chat("Match launch failed: " + err);
        }
    };
    m_lobby_client.set_callbacks(std::move(net_cb));

    render();
    SDL_ShowWindow(m_window);
    SDL_MaximizeWindow(m_window);
    m_updater.start_check(m_lobby.profile.server_host);

    m_running = true;
    return true;
}

int Application::run() {
    using clock = std::chrono::steady_clock;
    constexpr double fixed_dt = 1.0 / 60.0;

    auto previous = clock::now();
    double accumulator = 0.0;

    while (m_running) {
        const auto now = clock::now();
        const double frame_dt = std::chrono::duration<double>(now - previous).count();
        previous = now;
        accumulator += frame_dt;

        handle_events();

        while (accumulator >= fixed_dt) {
            update(fixed_dt);
            accumulator -= fixed_dt;
        }

        render();
    }

    return 0;
}

void Application::handle_events() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        ImGui_ImplSDL2_ProcessEvent(&event);
        if (event.type == SDL_QUIT) {
            m_running = false;
        } else if (event.type == SDL_KEYDOWN &&
                   (event.key.keysym.sym == SDLK_RETURN || event.key.keysym.sym == SDLK_KP_ENTER) &&
                   (event.key.keysym.mod & KMOD_ALT) && !event.key.repeat) {
            const Uint32 flags = SDL_GetWindowFlags(m_window);
            const bool is_fs = (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;
            if (is_fs) {
                SDL_SetWindowFullscreen(m_window, 0);
                apply_non_maximized_4_3(m_window);
            } else {
                SDL_SetWindowFullscreen(m_window, SDL_WINDOW_FULLSCREEN_DESKTOP);
            }
        } else if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE) {
            const auto ust = m_updater.state();
            const bool update_locked = (ust == netcode::UpdateState::Available ||
                                        ust == netcode::UpdateState::Downloading ||
                                        ust == netcode::UpdateState::ReadyToRestart);
            if (!update_locked && m_lobby.active_modal != ui::ModalType::None) {
                m_lobby.active_modal = ui::ModalType::None;
            }
        }
    }
}

void Application::update(double /*dt_seconds*/) {
    const auto ust = m_updater.state();
    if (ust == netcode::UpdateState::Available ||
        ust == netcode::UpdateState::Downloading ||
        ust == netcode::UpdateState::ReadyToRestart) {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.disconnect(m_lobby);
        }
        m_update_prompted = true;
        m_lobby.active_modal = ui::ModalType::AutoUpdater;
    } else if (ust != netcode::UpdateState::Checking && ust != netcode::UpdateState::Idle) {
        m_lobby_client.poll(m_lobby);
    }
    poll_chat_bridge();
    if (ust == netcode::UpdateState::ReadyToRestart) {
        m_running = false;
    }
    if (core::EmulatorRegistry::poll_process_exited(m_active_emu_process)) {
        close_chat_bridge();
        m_lobby_client.set_in_match(false);
        if (!m_opponent_already_disconnected) {
            m_lobby_client.send_match_chat("__BSNES_APP_CLOSED__");
        }
        m_opponent_already_disconnected = false;
        m_lobby_client.send_match_finish();
        m_lobby_client.send_status(m_lobby.profile.available);
        push_system_chat("Emulator exited — returned to lobby.");
    }
    if (m_netcode && m_core && m_netcode->is_active()) {
        m_netcode->advance_frame(*m_core, 0);
    }
}

void Application::render() {
    ImGui_ImplSDLRenderer2_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    const ui::ThemePalette& theme = ui::get_theme(m_lobby.profile.theme_idx);

    auto ensure_up_to_date = [&]() -> bool {
        if (!m_updater.verify_latest_build(m_lobby.profile.server_host)) {
            m_update_prompted = true;
            m_lobby.active_modal = ui::ModalType::AutoUpdater;
            return false;
        }
        return true;
    };

    ui::LobbyCallbacks lobby_cb;
    lobby_cb.on_play_offline = [this]() {
        m_lobby.active_modal = ui::ModalType::PlayOffline;
    };
    lobby_cb.on_launch_rom_offline = [this](const std::string& rom_path, const std::string& game_name) {
        const auto* cfg = m_emulators.find_by_id("bsnes");
        if (!cfg) {
            push_system_chat("bsnes emulator is not configured.");
            return;
        }
        std::string err;
        if (m_emulators.launch_offline(*cfg, rom_path, err)) {
            push_system_chat("Launched bsnes (" + game_name + ").");
        } else {
            push_system_chat("Launch failed: " + err);
        }
    };
    lobby_cb.on_host_match = [this, ensure_up_to_date](const std::string& game_name) {
        if (!ensure_up_to_date()) return;
        m_lobby.is_hosting = true;
        m_lobby.hosted_game = game_name;
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_host_open(game_name, m_lobby.profile.default_delay);
        } else {
            m_lobby.open_hosts.insert(
                m_lobby.open_hosts.begin(),
                ui::HostedRoom{"self", m_lobby.profile.nickname, game_name, m_lobby.profile.default_delay, true}
            );
        }
        push_system_chat("Hosting '" + game_name + "' on bsnes — waiting for an opponent to join...");
    };
    lobby_cb.on_cancel_host = [this]() {
        m_lobby.is_hosting = false;
        m_lobby.hosted_game.clear();
        m_lobby.match_room = ui::MatchRoomState{};
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_host_cancel();
        } else {
            auto& hosts = m_lobby.open_hosts;
            hosts.erase(
                std::remove_if(hosts.begin(), hosts.end(), [](const ui::HostedRoom& h) { return h.is_self; }),
                hosts.end()
            );
        }
        push_system_chat("Cancelled hosted match.");
    };
    lobby_cb.on_join_host = [this, ensure_up_to_date](const ui::HostedRoom& host) {
        if (!ensure_up_to_date()) return;
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_host_join(host.host_id);
        } else {
            m_lobby.match_room = ui::MatchRoomState{};
            m_lobby.match_room.active = true;
            m_lobby.match_room.is_host = false;
            m_lobby.match_room.host_id = host.host_id;
            m_lobby.match_room.host_name = host.host_name;
            m_lobby.match_room.guest_name = m_lobby.profile.nickname;
            m_lobby.match_room.game = host.game;
            m_lobby.match_room.delay_frames = host.delay_frames;
            m_lobby.match_room.chat_messages.push_back({
                current_hhmm(), "SYSTEM", "Joined " + host.host_name + "'s room (Preview Mode).", true
            });
        }
        push_system_chat("Joined " + host.host_name + "'s room (" + host.game + ").");
    };
    lobby_cb.on_send_room_chat = [this](const std::string& msg) {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_room_chat(msg);
        } else {
            m_lobby.match_room.chat_messages.push_back({
                current_hhmm(), m_lobby.profile.nickname, msg, false
            });
        }
    };
    lobby_cb.on_start_match_room = [this, ensure_up_to_date]() {
        if (!ensure_up_to_date()) return;
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_room_start();
        } else {
            push_system_chat("Preview Mode: Start Match clicked for " + m_lobby.match_room.game + ".");
        }
    };
    lobby_cb.on_leave_match_room = [this]() {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_room_leave();
        } else {
            auto& hosts = m_lobby.open_hosts;
            hosts.erase(
                std::remove_if(hosts.begin(), hosts.end(), [](const ui::HostedRoom& h) { return h.is_self; }),
                hosts.end()
            );
        }
        m_lobby.match_room = ui::MatchRoomState{};
        m_lobby.is_hosting = false;
        m_lobby.hosted_game.clear();
        push_system_chat("Left match room.");
    };
    lobby_cb.on_trigger_incoming_challenge = [this]() {
        m_lobby.incoming_challenge = ui::IncomingChallenge{
            "SubZero_BR", "MAME", "umk3", "FT3", "P2P", 2
        };
        m_lobby.active_modal = ui::ModalType::IncomingChallenge;
        play_challenge_sound();
    };
    lobby_cb.on_watch_match = [this](const ui::LiveMatch& match) {
        push_system_chat("Spectate requested for " + match.p1_name + " vs " + match.p2_name + " (" + match.game + ").");
    };
    lobby_cb.on_send_chat = [this](const std::string& msg) {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_chat(msg);
        } else {
            m_lobby.chat_messages.push_back({current_hhmm(), m_lobby.profile.nickname, msg, false});
        }
    };

    ui::ModalCallbacks modal_cb;
    modal_cb.on_theme_changed = [this](int theme_idx) {
        ui::apply_imgui_theme(ui::get_theme(theme_idx));
        save_persisted_profile(m_lobby.profile);
    };
    modal_cb.on_profile_saved = [this]() {
        save_persisted_profile(m_lobby.profile);
        m_lobby_client.send_profile_update(m_lobby);
    };
    modal_cb.on_exit_app = [this]() {
        m_running = false;
    };
    modal_cb.on_send_challenge = [this, ensure_up_to_date](const ui::ChallengeDraft& draft) {
        if (!ensure_up_to_date()) return;
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_challenge(draft);
        }
        push_system_chat(
            "Challenge sent to " + draft.target_player_name +
            " [" + draft.emulator_id + " • " + draft.game_name + "]."
        );
    };
    modal_cb.on_accept_challenge = [this, ensure_up_to_date](const ui::IncomingChallenge& inc) {
        if (!ensure_up_to_date()) return;
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_challenge_response(inc, true);
        }
        push_system_chat("Accepted challenge from " + inc.challenger_name + " (" + inc.emulator + " • " + inc.game + ").");
    };
    modal_cb.on_decline_challenge = [this]() {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_challenge_response(m_lobby.incoming_challenge, false);
        }
        push_system_chat("Declined incoming challenge.");
    };
    modal_cb.on_play_replay = [this](const ui::ReplayEntry& rep) {
        push_system_chat("Replay playback requested: " + rep.id + " (" + rep.game + ").");
    };
    modal_cb.on_launch_offline = [this](const std::string& emu_id, const std::string& rom_path) {
        const auto* cfg = m_emulators.find_by_id(emu_id);
        if (!cfg) {
            push_system_chat("Emulator not found: " + emu_id);
            return;
        }
        std::string err;
        if (m_emulators.launch_offline(*cfg, rom_path, err)) {
            push_system_chat("Launched " + cfg->name + " (" + rom_path + ").");
        } else {
            push_system_chat("Launch failed: " + err);
        }
    };

    modal_cb.on_confirm_host = [this, ensure_up_to_date](const ui::HostDraft& draft) {
        if (!ensure_up_to_date()) return;
        m_lobby.is_hosting = true;
        m_lobby.hosted_game = draft.game_name;
        m_lobby.match_room = ui::MatchRoomState{};
        m_lobby.match_room.active = true;
        m_lobby.match_room.is_host = true;
        m_lobby.match_room.host_name = m_lobby.profile.nickname;
        m_lobby.match_room.game = draft.game_name;
        m_lobby.match_room.mode = (draft.mode_idx == 1) ? "RELAY" : "P2P";
        m_lobby.match_room.delay_frames = draft.delay_frames;
        m_lobby.match_room.chat_messages.push_back({
            current_hhmm(), "SYSTEM", "Room opened for " + draft.game_name + ". Waiting for opponent...", true
        });
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_host_open(draft.game_name, draft.delay_frames, m_lobby.match_room.mode);
        } else {
            m_lobby.open_hosts.insert(
                m_lobby.open_hosts.begin(),
                ui::HostedRoom{"self", m_lobby.profile.nickname, draft.game_name, draft.delay_frames, true}
            );
        }
        push_system_chat(
            "Hosting '" + draft.game_name + "' (" + m_lobby.match_room.mode + ", delay=" +
            std::to_string(draft.delay_frames) + "f) — waiting for opponent..."
        );
    };

    ui::render_lobby_dashboard(m_lobby, m_emulators, m_textures, theme, lobby_cb);
    ui::render_active_modal(m_lobby, m_emulators, m_textures, theme, modal_cb, &m_updater);

    ImGui::Render();

    SDL_SetRenderDrawColor(
        m_renderer,
        static_cast<Uint8>(theme.bg.x * 255.0f),
        static_cast<Uint8>(theme.bg.y * 255.0f),
        static_cast<Uint8>(theme.bg.z * 255.0f),
        255
    );
    SDL_RenderClear(m_renderer);
    ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), m_renderer);
    SDL_RenderPresent(m_renderer);
}

void Application::play_challenge_sound() {
    return;
}

void Application::push_system_chat(const std::string& text) {
    m_lobby.chat_messages.push_back({current_hhmm(), "SYSTEM", text, true});
    m_lobby.scroll_chat_to_bottom = true;
}

void Application::open_chat_bridge(int local_port) {
#ifdef _WIN32
    close_chat_bridge();
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return;

    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(local_port + 21));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        m_chat_bridge_sock = static_cast<uintptr_t>(s);
        m_chat_bsnes_port = local_port + 20;
    } else {
        closesocket(s);
    }
#else
    (void)local_port;
#endif
}

void Application::close_chat_bridge() {
#ifdef _WIN32
    if (m_chat_bridge_sock != static_cast<uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(m_chat_bridge_sock));
        m_chat_bridge_sock = static_cast<uintptr_t>(INVALID_SOCKET);
    }
#endif
}

void Application::poll_chat_bridge() {
#ifdef _WIN32
    if (m_chat_bridge_sock == static_cast<uintptr_t>(INVALID_SOCKET)) return;
    SOCKET s = static_cast<SOCKET>(m_chat_bridge_sock);
    char buf[512];
    for (;;) {
        const int n = recvfrom(s, buf, sizeof(buf) - 1, 0, nullptr, nullptr);
        if (n <= 0) break;
        buf[n] = '\0';
        std::string msg(buf, static_cast<size_t>(n));
        if (msg.rfind("CHAT:", 0) == 0) {
            msg = msg.substr(5);
        }
        if (!msg.empty()) {
            m_lobby_client.send_match_chat(msg);
        }
    }
#endif
}

} // namespace client
