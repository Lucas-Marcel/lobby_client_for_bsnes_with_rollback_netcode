#include "app/Application.hpp"

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <SDL_syswm.h>
#endif

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/AppVersion.hpp"
#include "core/SpeedrunStore.hpp"
#include "ui/I18n.hpp"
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
        lobby.profile.language_idx = std::clamp(j.value("language_idx", lobby.profile.language_idx), 0, 2);
        lobby.profile.voice_ptt_vk = j.value("voice_ptt_vk", lobby.profile.voice_ptt_vk);
        lobby.profile.voice_volume = std::clamp(j.value("voice_volume", lobby.profile.voice_volume), 0.0f, 2.0f);
        lobby.profile.voice_input_device = j.value("voice_input_device", lobby.profile.voice_input_device);
        lobby.profile.voice_output_device = j.value("voice_output_device", lobby.profile.voice_output_device);
        if (j.contains("friends") && j["friends"].is_array()) {
            lobby.profile.friends.clear();
            for (const auto& f : j["friends"]) {
                if (f.is_string()) {
                    const std::string fn = f.get<std::string>();
                    if (!fn.empty()) lobby.profile.friends.push_back(fn);
                }
            }
        }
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
            {"default_delay", profile.default_delay},
            {"language_idx", profile.language_idx},
            {"voice_ptt_vk", profile.voice_ptt_vk},
            {"voice_volume", profile.voice_volume},
            {"voice_input_device", profile.voice_input_device},
            {"voice_output_device", profile.voice_output_device},
            {"friends", profile.friends}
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
    : m_lobby(ui::LobbyState::create_preview_state()) {}

Application::~Application() {
    if (m_active_emu_process) {
#ifdef _WIN32
        CloseHandle(static_cast<HANDLE>(m_active_emu_process));
#endif
        m_active_emu_process = nullptr;
    }
    if (m_offline_emu_process) {
#ifdef _WIN32
        CloseHandle(static_cast<HANDLE>(m_offline_emu_process));
#endif
        m_offline_emu_process = nullptr;
    }
    if (m_spectate_emu_process) {
#ifdef _WIN32
        CloseHandle(static_cast<HANDLE>(m_spectate_emu_process));
#endif
        m_spectate_emu_process = nullptr;
    }
    close_chat_bridge();
    if (m_audio_device != 0) {
        SDL_CloseAudioDevice(m_audio_device);
        m_audio_device = 0;
    }
    if (m_challenge_wav_buf) {
        SDL_FreeWAV(m_challenge_wav_buf);
        m_challenge_wav_buf = nullptr;
    }
    if (m_imgui_initialized) {
        stop_spectate();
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

#ifdef _WIN32
namespace {
void apply_dark_titlebar(SDL_Window* win) {
    if (!win) return;
    SDL_SysWMinfo wmInfo{};
    SDL_VERSION(&wmInfo.version);
    if (!SDL_GetWindowWMInfo(win, &wmInfo)) return;
    HWND hwnd = wmInfo.info.win.window;
    if (HMODULE hUx = LoadLibraryA("uxtheme.dll")) {
        using PFN_SetPreferredAppMode = int(WINAPI*)(int);
        using PFN_AllowDarkModeForWindow = BOOL(WINAPI*)(HWND, BOOL);
        using PFN_FlushMenuThemes = void(WINAPI*)();
        if (auto pPreferred = reinterpret_cast<PFN_SetPreferredAppMode>(
                reinterpret_cast<void*>(GetProcAddress(hUx, MAKEINTRESOURCEA(135))))) {
            pPreferred(2); // ForceDark
        }
        if (auto pAllowWin = reinterpret_cast<PFN_AllowDarkModeForWindow>(
                reinterpret_cast<void*>(GetProcAddress(hUx, MAKEINTRESOURCEA(133))))) {
            pAllowWin(hwnd, TRUE);
        }
        if (auto pFlush = reinterpret_cast<PFN_FlushMenuThemes>(
                reinterpret_cast<void*>(GetProcAddress(hUx, MAKEINTRESOURCEA(136))))) {
            pFlush();
        }
        FreeLibrary(hUx);
    }
    if (HMODULE hDwm = LoadLibraryA("dwmapi.dll")) {
        using PFN_DwmSetWindowAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        if (auto pDwmSetAttr = reinterpret_cast<PFN_DwmSetWindowAttribute>(
                reinterpret_cast<void*>(GetProcAddress(hDwm, "DwmSetWindowAttribute")))) {
            const BOOL dark = TRUE;
            pDwmSetAttr(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
            pDwmSetAttr(hwnd, 19 /* pre-20H1 dark mode */, &dark, sizeof(dark));
            const COLORREF black_caption = RGB(0, 0, 0);
            pDwmSetAttr(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &black_caption, sizeof(black_caption));
            const COLORREF white_text = RGB(240, 244, 248);
            pDwmSetAttr(hwnd, 36 /* DWMWA_TEXT_COLOR */, &white_text, sizeof(white_text));
        }
        FreeLibrary(hDwm);
    }
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}
} // namespace
#endif

bool Application::init(const std::string& title, int width, int height) {
    auto report_init_error = [&](const std::string& what) {
        const std::string msg = what + ": " + SDL_GetError();
        std::cerr << "[Application] " << msg << '\n';
#ifdef _WIN32
        MessageBoxA(nullptr, msg.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
#endif
    };

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        report_init_error("SDL_Init failed");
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
        report_init_error("SDL_CreateWindow failed");
        return false;
    }
#ifdef _WIN32
    {
        SDL_SysWMinfo wmInfo{};
        SDL_VERSION(&wmInfo.version);
        if (SDL_GetWindowWMInfo(m_window, &wmInfo)) {
            HWND hwnd = wmInfo.info.win.window;
            HINSTANCE hInst = GetModuleHandleA(nullptr);
            HICON hBig = static_cast<HICON>(LoadImageA(hInst, MAKEINTRESOURCEA(101), IMAGE_ICON, 256, 256, LR_SHARED));
            HICON hSmall = static_cast<HICON>(LoadImageA(hInst, MAKEINTRESOURCEA(101), IMAGE_ICON, 32, 32, LR_SHARED));
            if (hBig) SendMessageA(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hBig));
            if (hSmall) SendMessageA(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hSmall));
            apply_dark_titlebar(m_window);
        }
    }
#endif
    std::cout << "[Application] v" << ROLLBACK_CLIENT_APP_VERSION << " (rev " << ROLLBACK_CLIENT_BUILD_REV << ")\n";

    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d11");
    m_renderer = SDL_CreateRenderer(
        m_window,
        -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
    );
    if (!m_renderer) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "");
        m_renderer = SDL_CreateRenderer(
            m_window,
            -1,
            SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
        );
    }
    if (!m_renderer) {
        m_renderer = SDL_CreateRenderer(m_window, -1, SDL_RENDERER_ACCELERATED);
    }
    if (!m_renderer) {
        m_renderer = SDL_CreateRenderer(m_window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!m_renderer) {
        report_init_error("SDL_CreateRenderer failed");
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
    core::load_speedruns(m_lobby.speedruns);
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
    net_cb.on_incoming_challenge = [this](const ui::IncomingChallenge& inc) {
        const int lang = m_lobby.profile.language_idx;
        if (!m_updater.verify_latest_build_async(m_lobby.profile.server_host)) {
            m_update_prompted = true;
            m_lobby.active_modal = ui::ModalType::AutoUpdater;
            if (m_lobby_client.is_connected()) {
                m_lobby_client.send_challenge_response(inc, false, "Needs to update client.");
            }
            push_system_chat(
                std::string(ui::tr(lang,
                    "Update required before accepting challenge from ",
                    "Atualização necessária antes de aceitar desafio de ",
                    "Actualización requerida antes de aceptar el desafío de ")) + inc.challenger_name + "."
            );
            play_challenge_sound();
            return;
        }
        if (const auto* cfg = m_emulators.find_by_id(inc.emulator)) {
            std::string rom_err;
            if (!m_emulators.is_rom_compatible(*cfg, inc.game, &rom_err, inc.rom_hash)) {
                push_system_chat(
                    std::string(ui::tr(lang,
                        "Incoming challenge from ",
                        "Desafio recebido de ",
                        "Desafío recibido de ")) + inc.challenger_name +
                    " (" + inc.game + "): " + ui::translate_rom_reason(lang, rom_err)
                );
            }
        }
        m_lobby.active_modal = ui::ModalType::IncomingChallenge;
#ifdef _WIN32
        if (m_window) {
            SDL_SysWMinfo wmInfo{};
            SDL_VERSION(&wmInfo.version);
            if (SDL_GetWindowWMInfo(m_window, &wmInfo)) {
                FLASHWINFO fi{};
                fi.cbSize = sizeof(fi);
                fi.hwnd = wmInfo.info.win.window;
                fi.dwFlags = FLASHW_ALL | FLASHW_TIMERNOFG;
                fi.uCount = 5;
                fi.dwTimeout = 0;
                FlashWindowEx(&fi);
            }
        }
#endif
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
            dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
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
            dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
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
        const int max_ra = std::clamp(info.delay, 0, 3);
        const int chosen_ra = m_lobby.match_room.active ? m_lobby.match_room.runahead_frames : m_pending_runahead;
        params.runahead_frames = (chosen_ra >= 0) ? std::clamp(chosen_ra, 0, max_ra) : -1;
        m_pending_runahead = -1;
        params.format = info.format;
        params.mode = info.mode;
        params.server_host = m_lobby.profile.server_host;
        m_lobby.post_match_report.active = false;
        m_lobby.post_match_report.opponent = info.opponent_name;
        m_lobby.post_match_report.game = info.game;
        m_lobby.post_match_report.was_koth = m_lobby.koth_room.active || m_lobby.tournament.active;
        if (params.is_host) {
            params.p1_name = m_lobby.profile.nickname;
            params.p2_name = info.opponent_name;
        } else {
            params.p1_name = info.opponent_name;
            params.p2_name = m_lobby.profile.nickname;
        }
        {
            std::error_code ec;
            const auto rep_dir = core::speedruns_file_path().parent_path() / "replays";
            std::filesystem::create_directories(rep_dir, ec);
            auto safe_part = [](const std::string& s) {
                std::string out;
                for (char c : s) {
                    if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') out.push_back(c);
                    else if (c == ' ') out.push_back('_');
                }
                if (out.size() > 28) out.resize(28);
                return out.empty() ? std::string("match") : out;
            };
            const std::time_t now_t = std::time(nullptr);
            std::tm tm_now{};
#ifdef _WIN32
            localtime_s(&tm_now, &now_t);
#else
            localtime_r(&now_t, &tm_now);
#endif
            char ts_buf[32] = {};
            std::snprintf(ts_buf, sizeof(ts_buf), "%04d%02d%02d_%02d%02d%02d",
                tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
            const std::string gstem = std::filesystem::path(info.game).stem().string();
            params.replay_out_path = (rep_dir / (std::string(ts_buf) + "_" + safe_part(gstem) + "_" + safe_part(params.p1_name) + "_vs_" + safe_part(params.p2_name) + ".sbrep")).string();
        }

        // Load per-game automatic win/loss detection rule (assets/match_rules.json)
        m_match_result_path.clear();
        m_match_result_reported = false;
        if (m_lobby.koth_room.active) {
            const std::string gstem = std::filesystem::path(info.game).stem().string();
            std::string gl = gstem;
            for (char& c : gl) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            std::error_code ec;
            const auto rules_path = std::filesystem::current_path(ec) / "assets" / "match_rules.json";
            std::ifstream rf(rules_path);
            if (!rf.is_open()) {
                const auto alt = core::speedruns_file_path().parent_path() / "assets" / "match_rules.json";
                rf.open(alt);
            }
            if (rf.is_open()) {
                try {
                    const auto j = nlohmann::json::parse(rf);
                    if (j.contains("rules") && j["rules"].is_array()) {
                        for (const auto& rule : j["rules"]) {
                            if (!rule.value("enabled", false)) continue;
                            bool matched = false;
                            if (rule.contains("match") && rule["match"].is_array()) {
                                for (const auto& m : rule["match"]) {
                                    if (!m.is_string()) continue;
                                    std::string ml = m.get<std::string>();
                                    for (char& c : ml) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                    if (!ml.empty() && gl.find(ml) != std::string::npos) {
                                        matched = true;
                                        break;
                                    }
                                }
                            }
                            if (!matched) continue;
                            const auto out_path = core::speedruns_file_path().parent_path() / "match_result.txt";
                            std::filesystem::remove(out_path, ec);
                            m_match_result_path = out_path.string();
                            std::string margs = "--match-result-out=\"" + m_match_result_path + "\"";
                            if (rule.contains("p1_hp_addr") && rule["p1_hp_addr"].is_string()) {
                                margs += " --match-rule-p1-hp=" + rule["p1_hp_addr"].get<std::string>();
                            }
                            if (rule.contains("p2_hp_addr") && rule["p2_hp_addr"].is_string()) {
                                margs += " --match-rule-p2-hp=" + rule["p2_hp_addr"].get<std::string>();
                            }
                            if (rule.contains("p1_rounds_addr") && rule["p1_rounds_addr"].is_string()) {
                                margs += " --match-rule-p1-rounds=" + rule["p1_rounds_addr"].get<std::string>();
                            }
                            if (rule.contains("p2_rounds_addr") && rule["p2_rounds_addr"].is_string()) {
                                margs += " --match-rule-p2-rounds=" + rule["p2_rounds_addr"].get<std::string>();
                            }
                            margs += " --match-rule-rounds=" + std::to_string(rule.value("rounds_to_win", 2));
                            margs += " --match-rule-max-hp=" + std::to_string(rule.value("max_hp", 166));
                            margs += " --match-rule-min-frames=" + std::to_string(rule.value("min_active_frames", 180));
                            params.match_detect_args = std::move(margs);
                            push_system_chat("Auto-detecção de vitória/derrota ativada para: " + rule.value("name", gstem));
                            break;
                        }
                    }
                } catch (...) {
                }
            }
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
        void* spawned = nullptr;
        if (m_emulators.launch_netplay(*cfg, params, err, &spawned)) {
            if (m_active_emu_process) {
                core::EmulatorRegistry::poll_process_exited(m_active_emu_process);
#ifdef _WIN32
                if (m_active_emu_process) {
                    CloseHandle(static_cast<HANDLE>(m_active_emu_process));
                    m_active_emu_process = nullptr;
                }
#endif
            }
            m_active_emu_process = spawned;
            m_lobby.is_hosting = false;
            m_lobby.hosted_game.clear();
            m_lobby.match_room = ui::MatchRoomState{};
            m_opponent_already_disconnected = false;
            m_lobby_client.set_in_match(true);
            open_chat_bridge(info.local_port);
            if (!m_lobby.profile.server_host.empty() && !params.p1_name.empty()) {
                m_voice.start(m_lobby.profile.server_host, 7006, params.p1_name, m_lobby.profile.nickname);
                m_lobby.voice.room_label = params.p1_name + " vs " + params.p2_name;
            }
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
#ifdef _WIN32
    apply_dark_titlebar(m_window);
#endif
    m_updater.start_check(m_lobby.profile.server_host);
    m_upnp.start_mapping(7000, "Super Bbattle");
    m_lobby.rompack_configured = m_rompack_sync.is_configured();
    m_translated_sync.configure_files("rompack_translated_url.txt", "rompack_translated_state.txt");
    if (const auto* cfg = m_emulators.find_by_id("bsnes")) {
        if (m_lobby.rompack_configured) {
            m_rompack_sync.start_sync(cfg->roms_dir, false);
        }
        if (m_translated_sync.is_configured() && !cfg->roms_dir.empty()) {
            const std::string tr_dir = (std::filesystem::path(cfg->roms_dir) / "Traduzidas").string();
            m_translated_sync.start_sync(tr_dir, false);
        }
    }

    m_voice.set_ptt_vk(m_lobby.profile.voice_ptt_vk);
    m_voice.set_volume(m_lobby.profile.voice_volume);
    m_voice.set_devices(m_lobby.profile.voice_input_device, m_lobby.profile.voice_output_device);
    m_lobby.voice.volume = m_lobby.profile.voice_volume;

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
        const double frame_dt = std::min(0.1, std::chrono::duration<double>(now - previous).count());
        previous = now;
        accumulator += frame_dt;

        handle_events();

        while (accumulator >= fixed_dt) {
            update(fixed_dt);
            accumulator -= fixed_dt;
        }

        const bool minimized = m_window && (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) != 0;
        if (minimized) {
            SDL_Delay(16);
        } else {
            render();
        }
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
    poll_spectate();
    {
        const auto rst = m_rompack_sync.state();
        const auto tst = m_translated_sync.state();
        const bool main_busy = (rst == netcode::RomPackState::Checking ||
                                rst == netcode::RomPackState::Downloading ||
                                rst == netcode::RomPackState::Extracting);
        const bool tr_busy = (tst == netcode::RomPackState::Checking ||
                              tst == netcode::RomPackState::Downloading ||
                              tst == netcode::RomPackState::Extracting);
        m_lobby.rompack_busy = main_busy || tr_busy;
        m_lobby.rompack_status = main_busy
            ? m_rompack_sync.status_message()
            : (tr_busy ? (std::string("[Traduzidas] ") + m_translated_sync.status_message()) : m_rompack_sync.status_message());
        bool sync_ok = false;
        std::string sync_msg;
        if (m_rompack_sync.consume_finished(sync_ok, sync_msg)) {
            m_emulators.invalidate_rom_cache("bsnes");
            m_lobby.rompack_sync_rev++;
            if (!sync_msg.empty()) {
                push_system_chat(sync_msg);
            }
        }
    }
    {
        bool tr_ok = false;
        std::string tr_msg;
        if (m_translated_sync.consume_finished(tr_ok, tr_msg)) {
            m_emulators.invalidate_rom_cache("bsnes");
            m_lobby.rompack_sync_rev++;
            if (!tr_msg.empty()) {
                push_system_chat(std::string("[Traduzidas] ") + tr_msg);
            }
        }
    }
    if (ust == netcode::UpdateState::ReadyToRestart) {
        m_running = false;
    }
    // Poll automatic KOTH / Crew Battle win/loss result written by bsnes
    if (!m_match_result_path.empty() && !m_match_result_reported && m_lobby.koth_room.active) {
        std::ifstream mf(m_match_result_path);
        if (mf.is_open()) {
            std::string line;
            std::string winner;
            while (std::getline(mf, line)) {
                if (line.rfind("winner=", 0) == 0) {
                    winner = line.substr(7);
                    while (!winner.empty() && (winner.back() == '\r' || winner.back() == '\n' || winner.back() == ' ')) {
                        winner.pop_back();
                    }
                }
            }
            if (winner == "P1" || winner == "P2") {
                m_match_result_reported = true;
                m_lobby_client.send_koth_report(winner, false);
                push_system_chat("Auto-detecção: " + winner + " venceu! Resultado enviado automaticamente para a sala.");
            }
        }
    }

    if (core::EmulatorRegistry::poll_process_exited(m_active_emu_process)) {
        m_match_result_path.clear();
        m_match_result_reported = false;
        close_chat_bridge();
        m_voice.stop();
        m_lobby_client.set_in_match(false);
        if (!m_opponent_already_disconnected) {
            m_lobby_client.send_match_chat("__BSNES_APP_CLOSED__");
        }
        m_opponent_already_disconnected = false;
        m_lobby_client.send_match_finish();
        m_lobby_client.send_status(m_lobby.profile.available);
        if (!m_lobby.post_match_report.was_koth && !m_lobby.post_match_report.opponent.empty()) {
            m_lobby.post_match_report.active = true;
        }
        push_system_chat("Emulator exited - returned to lobby.");
    }
    if (core::EmulatorRegistry::poll_process_exited(m_spectate_emu_process)) {
        close_chat_bridge();
        m_voice.stop();
        m_spectating_p1.clear();
        m_lobby_client.send_spectate_leave();
    }
    m_lobby.voice.active = m_voice.is_active();
    if (m_lobby.voice.active) {
        m_lobby.voice.mic_muted = m_voice.is_mic_muted();
        m_lobby.voice.deafened = m_voice.is_deafened();
        m_lobby.voice.transmitting = m_voice.is_transmitting();
        m_lobby.voice.volume = m_voice.volume();
        m_lobby.voice.mic_level = m_voice.mic_level();
        m_lobby.voice.peer_count = m_voice.peer_count();
        m_lobby.voice.speakers = m_voice.active_speakers();
    } else {
        m_lobby.voice.transmitting = false;
        m_lobby.voice.mic_level = 0.0f;
        m_lobby.voice.peer_count = 0;
        m_lobby.voice.speakers.clear();
    }
    auto read_emu_speedrun_result = [&](uint64_t& out_ms, bool& out_saved) -> bool {
        if (m_speedrun_result_path.empty()) return false;
        std::ifstream rf(m_speedrun_result_path);
        if (!rf.is_open()) return false;
        uint64_t ms = 0;
        bool saved = false;
        std::string line;
        while (std::getline(rf, line)) {
            if (line.rfind("ms=", 0) == 0) {
                ms = std::strtoull(line.c_str() + 3, nullptr, 10);
            } else if (line.rfind("saved=", 0) == 0) {
                saved = (std::atoi(line.c_str() + 6) != 0);
            }
        }
        out_ms = ms;
        out_saved = saved;
        return ms > 0;
    };

    auto save_speedrun_entry = [&](uint64_t ms, const char* chat_prefix) {
        static const char* const kCats[] = {"Any%", "100%", "Warpless", "All Stages"};
        std::string cat = "Any%";
        if (m_lobby.speedrun_category_idx >= 0 && m_lobby.speedrun_category_idx < 4) {
            cat = kCats[m_lobby.speedrun_category_idx];
        } else if (m_lobby.speedrun_custom_category[0] != '\0') {
            cat = m_lobby.speedrun_custom_category;
        }
        ui::SpeedrunEntry entry;
        entry.id = core::generate_speedrun_id();
        entry.game = m_lobby.speedrun_active_game;
        entry.category = cat;
        entry.runner = m_lobby.profile.nickname.empty() ? std::string("Player") : m_lobby.profile.nickname;
        entry.country = m_lobby.profile.country.empty() ? std::string("BR") : m_lobby.profile.country;
        entry.time_ms = ms;
        entry.recorded_at = core::current_timestamp_str();
        entry.notes = m_lobby.speedrun_notes;
        m_lobby.speedruns.push_back(entry);
        core::save_speedruns(m_lobby.speedruns);
        m_lobby_client.send_speedrun_submit(entry);
        m_lobby.speedrun_feedback = "Saved: " + core::format_run_time_ms(ms) + " (" + cat + ")";
        m_lobby.speedrun_feedback_error = false;
        push_system_chat(std::string(chat_prefix) + " (" + m_lobby.speedrun_active_game + " " + cat + "): " + core::format_run_time_ms(ms));
    };

    if (m_offline_emu_process != nullptr && m_offline_emu_speedrun_active && !m_offline_emu_speedrun_saved) {
        uint64_t emu_ms = 0;
        bool emu_saved = false;
        if (read_emu_speedrun_result(emu_ms, emu_saved) && emu_saved && !m_lobby.speedrun_active_game.empty()) {
            m_offline_emu_speedrun_saved = true;
            save_speedrun_entry(emu_ms, "Speedrun saved from emulator");
        }
    }

    if (core::EmulatorRegistry::poll_process_exited(m_offline_emu_process)) {
        if (m_offline_emu_speedrun_active && !m_offline_emu_speedrun_saved) {
            uint64_t emu_ms = 0;
            bool emu_saved = false;
            const bool has_emu = read_emu_speedrun_result(emu_ms, emu_saved);
            if (has_emu && emu_saved && !m_lobby.speedrun_active_game.empty()) {
                save_speedrun_entry(emu_ms, "Speedrun saved from emulator");
            } else if (has_emu && emu_ms > 0 && !m_lobby.speedrun_active_game.empty()) {
                m_lobby.speedrun_save_prompt_game = m_lobby.speedrun_active_game;
                m_lobby.speedrun_save_prompt_ms = emu_ms;
                m_lobby.speedrun_save_prompt_open = true;
                m_lobby.active_tab = ui::MainTab::Speedrun;
                push_system_chat("Speedrun finished at " + core::format_run_time_ms(emu_ms) + " — confirm save in Speedrun tab.");
            }
        }
        m_offline_emu_speedrun_active = false;
        m_offline_emu_speedrun_saved = false;
    }
#ifdef _WIN32
    // When running in-emulator speedrun mode (--speedrun), bsnes owns F8/F10/F11 with frame-accurate timing.
    if (!m_offline_emu_speedrun_active && (m_offline_emu_process != nullptr || m_lobby.speedrun_timer.running)) {
        const bool f9_down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        const bool f10_down = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        const bool f11_down = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
        if (f9_down && !m_sr_f9_was_down && m_lobby.speedrun_timer.running) {
            m_lobby.speedrun_timer.split();
        }
        if (f10_down && !m_sr_f10_was_down) {
            if (m_lobby.speedrun_timer.running) {
                m_lobby.speedrun_timer.pause();
            } else if (m_lobby.speedrun_timer.elapsed_ms() > 0) {
                m_lobby.speedrun_timer.start();
            }
        }
        if (f11_down && !m_sr_f11_was_down && m_lobby.speedrun_timer.elapsed_ms() > 0 && !m_lobby.speedrun_active_game.empty()) {
            m_lobby.speedrun_timer.pause();
            const uint64_t save_ms = m_lobby.speedrun_timer.elapsed_ms();
            save_speedrun_entry(save_ms, "Speedrun saved");
            m_offline_emu_speedrun_active = false;
        }
        m_sr_f9_was_down = f9_down;
        m_sr_f10_was_down = f10_down;
        m_sr_f11_was_down = f11_down;
    } else {
        m_sr_f9_was_down = false;
        m_sr_f10_was_down = false;
        m_sr_f11_was_down = false;
    }
#endif
}

void Application::render() {
    if (m_window) {
        int win_w = 1280, win_h = 720;
        SDL_GetWindowSize(m_window, &win_w, &win_h);
        const float scale = std::clamp(static_cast<float>(win_w) / 1280.0f, 0.64f, 1.0f);
        ImGui::GetIO().FontGlobalScale = scale;
    }
    ImGui_ImplSDLRenderer2_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();

    const ui::ThemePalette& theme = ui::get_theme(m_lobby.profile.theme_idx);

    auto ensure_up_to_date = [&]() -> bool {
        if (!m_updater.verify_latest_build_async(m_lobby.profile.server_host)) {
            const int lang = m_lobby.profile.language_idx;
            push_system_chat(ui::tr(lang,
                "Update required before playing online. Please update the client.",
                "Atualização necessária antes de jogar online. Atualize o cliente.",
                "Actualización requerida antes de jugar en línea. Actualiza el cliente."));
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
    lobby_cb.on_open_input_settings = [this]() {
        const auto* cfg = m_emulators.find_by_id("bsnes");
        if (!cfg) {
            m_lobby.active_modal = ui::ModalType::ControllerConfig;
            return;
        }
        std::string err;
        if (m_emulators.launch_offline(*cfg, "", err, nullptr, "--input-settings")) {
            push_system_chat(ui::tr(m_lobby.profile.language_idx,
                "Opened bsnes Input Settings.",
                "Configurações de controle do bsnes abertas.",
                "Configuración de mando de bsnes abierta."));
        } else {
            push_system_chat("Failed to open bsnes Input Settings: " + err);
            m_lobby.active_modal = ui::ModalType::ControllerConfig;
        }
    };
    lobby_cb.on_launch_rom_offline = [this](const std::string& rom_path, const std::string& game_name, bool speedrun_mode) {
        const auto* cfg = m_emulators.find_by_id("bsnes");
        if (!cfg) {
            push_system_chat("bsnes emulator is not configured.");
            return;
        }
        std::string extra_args;
        if (speedrun_mode) {
            m_speedrun_result_path = (core::speedruns_file_path().parent_path() / "speedrun_result.txt").string();
            std::error_code ec;
            std::filesystem::remove(m_speedrun_result_path, ec);
            extra_args = "--speedrun --speedrun-out=\"" + m_speedrun_result_path + "\"";
        } else {
            m_speedrun_result_path.clear();
        }
        {
            std::error_code ec;
            const auto rep_dir = core::speedruns_file_path().parent_path() / "replays";
            std::filesystem::create_directories(rep_dir, ec);
            auto safe_part = [](const std::string& s) {
                std::string out;
                for (char c : s) {
                    if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') out.push_back(c);
                    else if (c == ' ') out.push_back('_');
                }
                if (out.size() > 28) out.resize(28);
                return out.empty() ? std::string("game") : out;
            };
            const std::time_t now_t = std::time(nullptr);
            std::tm tm_now{};
#ifdef _WIN32
            localtime_s(&tm_now, &now_t);
#else
            localtime_r(&now_t, &tm_now);
#endif
            char ts_buf[32] = {};
            std::snprintf(ts_buf, sizeof(ts_buf), "%04d%02d%02d_%02d%02d%02d",
                tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
            const std::string gstem = std::filesystem::path(rom_path.empty() ? game_name : rom_path).stem().string();
            const std::string mode_tag = speedrun_mode ? "Speedrun" : "Offline";
            const std::string rep_path = (rep_dir / (std::string(ts_buf) + "_" + safe_part(gstem) + "_" + safe_part(m_lobby.profile.nickname) + "_" + mode_tag + ".sbrep")).string();
            if (!extra_args.empty()) extra_args += " ";
            extra_args += "--replay-out=\"" + rep_path + "\" --netplay-p1=\"" + m_lobby.profile.nickname + "\" --netplay-p2=\"" + mode_tag + "\"";
        }
        std::string err;
        void* spawned = nullptr;
        if (m_emulators.launch_offline(*cfg, rom_path, err, &spawned, extra_args)) {
            if (m_offline_emu_process) {
                core::EmulatorRegistry::poll_process_exited(m_offline_emu_process);
#ifdef _WIN32
                if (m_offline_emu_process) {
                    CloseHandle(static_cast<HANDLE>(m_offline_emu_process));
                    m_offline_emu_process = nullptr;
                }
#endif
            }
            m_offline_emu_process = spawned;
            if (speedrun_mode) {
                m_lobby.speedrun_active_game = std::filesystem::path(game_name).stem().string();
                m_lobby.speedrun_save_prompt_open = false;
                m_lobby.speedrun_timer.reset();
                m_offline_emu_speedrun_active = true;
                m_offline_emu_speedrun_saved = false;
                push_system_chat("Launched bsnes (" + game_name + ") — speedrun timer active inside emulator (Frame 1).");
            } else {
                m_offline_emu_speedrun_active = false;
                m_offline_emu_speedrun_saved = false;
                push_system_chat("Launched bsnes (" + game_name + ").");
            }
        } else {
            push_system_chat("Launch failed: " + err);
        }
    };
    lobby_cb.on_host_match = [this, ensure_up_to_date](const std::string& game_name) {
        if (!ensure_up_to_date()) return;
        m_lobby.is_hosting = true;
        m_lobby.hosted_game = game_name;
        if (m_lobby_client.is_connected()) {
            std::string rhash;
            if (const auto* cfg = m_emulators.find_by_id("bsnes")) {
                rhash = m_emulators.compute_rom_hash(*cfg, game_name);
            }
            m_lobby_client.send_host_open(game_name, m_lobby.profile.default_delay, "P2P", rhash);
        } else {
            m_lobby.open_hosts.insert(
                m_lobby.open_hosts.begin(),
                ui::HostedRoom{"self", m_lobby.profile.nickname, game_name, m_lobby.profile.default_delay, true, ""}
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
        if (const auto* cfg = m_emulators.find_by_id("bsnes")) {
            std::string reason;
            if (!m_emulators.is_rom_compatible(*cfg, host.game, &reason, host.rom_hash)) {
                const int lang = m_lobby.profile.language_idx;
                push_system_chat(std::string(ui::tr(lang,
                    "Cannot join room: ",
                    "Não foi possível entrar na sala: ",
                    "No se puede entrar a la sala: ")) + ui::translate_rom_reason(lang, reason));
                return;
            }
        }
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
            push_system_chat("Joined " + host.host_name + "'s room (" + host.game + ").");
        }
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
            m_lobby_client.send_room_start(m_lobby.match_room.delay_frames);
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
    lobby_cb.on_room_delay_changed = [this](int delay_frames) {
        for (auto& h : m_lobby.open_hosts) {
            if (h.is_self) {
                h.delay_frames = delay_frames;
            }
        }
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_room_delay(delay_frames);
        }
    };
    lobby_cb.on_room_mode_changed = [this](const std::string& mode) {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_room_mode(mode);
        }
    };
    lobby_cb.on_trigger_incoming_challenge = [this]() {
        m_lobby.incoming_challenge = ui::IncomingChallenge{
            "self", "SubZero_BR", "MAME", "umk3", "FT3", 3, "P2P", 2, 0, ""
        };
        m_lobby.active_modal = ui::ModalType::IncomingChallenge;
#ifdef _WIN32
        if (m_window) {
            SDL_SysWMinfo wmInfo{};
            SDL_VERSION(&wmInfo.version);
            if (SDL_GetWindowWMInfo(m_window, &wmInfo)) {
                FLASHWINFO fi{};
                fi.cbSize = sizeof(fi);
                fi.hwnd = wmInfo.info.win.window;
                fi.dwFlags = FLASHW_ALL | FLASHW_TIMERNOFG;
                fi.uCount = 5;
                fi.dwTimeout = 0;
                FlashWindowEx(&fi);
            }
        }
#endif
        play_challenge_sound();
    };
    lobby_cb.on_watch_match = [this, ensure_up_to_date](const ui::LiveMatch& match) {
        if (!ensure_up_to_date()) return;
        start_spectate(match);
    };
    lobby_cb.on_send_chat = [this](const std::string& msg) {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_chat(msg);
        } else {
            m_lobby.chat_messages.push_back({current_hhmm(), m_lobby.profile.nickname, msg, false});
        }
    };
    lobby_cb.on_send_channel_chat = [this](const std::string& channel, const std::string& msg) {
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_channel_chat(channel, msg);
        } else {
            m_lobby.channel_chats[channel].push_back({current_hhmm(), m_lobby.profile.nickname, msg, false});
            m_lobby.scroll_channel_chat = true;
        }
    };
    lobby_cb.on_channel_changed = [this](const std::string& channel) {
        m_lobby_client.send_channel_join(channel);
        for (auto& p : m_lobby.players) {
            if (p.is_self) {
                p.channel = channel;
                break;
            }
        }
        // Auto-join/leave game room voice chat for both "Jogos" and "Traduzidas" channels
        // (never interrupts an active match or live spectate voice session).
        if (!m_active_emu_process && !m_spectate_emu_process) {
            if (!channel.empty() && !m_lobby.profile.server_host.empty()) {
                const std::string rkey = "chan:" + channel;
                if (m_voice.room_key() != rkey && m_voice.start(m_lobby.profile.server_host, 7006, rkey, m_lobby.profile.nickname)) {
                    m_lobby.voice.room_label = channel;
                    m_lobby.voice.active = true;
                }
            } else if (channel.empty() && m_voice.is_active() && m_voice.room_key().rfind("chan:", 0) == 0) {
                m_voice.stop();
                m_lobby.voice.active = false;
            }
        }
    };
    lobby_cb.on_language_changed = [this](int lang_idx) {
        m_lobby.profile.language_idx = std::clamp(lang_idx, 0, 2);
        save_persisted_profile(m_lobby.profile);
    };
    lobby_cb.on_status_changed = [this](bool available) {
        m_lobby.profile.available = available;
        for (auto& p : m_lobby.players) {
            if (p.is_self) {
                p.status = available ? ui::PlayerStatus::Available : ui::PlayerStatus::Away;
            }
        }
        m_lobby_client.send_status(available);
    };
    lobby_cb.on_sync_rompack = [this]() {
        if (const auto* cfg = m_emulators.find_by_id("bsnes")) {
            m_rompack_sync.start_sync(cfg->roms_dir, true);
            if (m_translated_sync.is_configured() && !cfg->roms_dir.empty()) {
                const std::string tr_dir = (std::filesystem::path(cfg->roms_dir) / "Traduzidas").string();
                m_translated_sync.start_sync(tr_dir, true);
            }
            push_system_chat("Checking ROM pack for updates...");
        }
    };
    lobby_cb.on_save_speedruns = [this]() {
        core::save_speedruns(m_lobby.speedruns);
    };
    lobby_cb.on_submit_speedrun = [this](const ui::SpeedrunEntry& entry) {
        m_lobby_client.send_speedrun_submit(entry);
    };
    lobby_cb.on_refresh_speedruns = [this]() {
        m_lobby_client.send_speedrun_list();
    };
    lobby_cb.on_voice_toggle_mic = [this](bool muted) {
        m_voice.set_mic_muted(muted);
        m_lobby.voice.mic_muted = muted;
    };
    lobby_cb.on_voice_toggle_deafen = [this](bool deafened) {
        m_voice.set_deafened(deafened);
        m_lobby.voice.deafened = deafened;
    };
    lobby_cb.on_voice_volume_changed = [this](float vol) {
        m_voice.set_volume(vol);
        m_lobby.voice.volume = vol;
        m_lobby.profile.voice_volume = vol;
        save_persisted_profile(m_lobby.profile);
    };
    lobby_cb.on_voice_leave = [this]() {
        m_voice.stop();
        m_lobby.voice.active = false;
    };
    lobby_cb.on_toggle_friend = [this](const std::string& name) {
        if (name.empty()) return;
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto it = std::find_if(m_lobby.profile.friends.begin(), m_lobby.profile.friends.end(), [&](const std::string& f) {
            std::string fl = f;
            for (char& c : fl) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return fl == lower;
        });
        if (it != m_lobby.profile.friends.end()) {
            m_lobby.profile.friends.erase(it);
        } else {
            m_lobby.profile.friends.push_back(name);
        }
        save_persisted_profile(m_lobby.profile);
    };
    lobby_cb.on_send_dm = [this](const std::string& target_name, const std::string& text) {
        m_lobby_client.send_dm(target_name, text);
    };
    lobby_cb.on_send_invite = [this](const std::string& target_name, const std::string& game, const std::string& mode, const std::string& room_id) {
        m_lobby_client.send_invite(target_name, game, mode, room_id);
        push_system_chat("Invite sent to " + target_name + (game.empty() ? "." : " for " + game + "."));
    };
    lobby_cb.on_accept_invite = [this, ensure_up_to_date](const ui::LobbyState::PendingInvite& invite) {
        if (!ensure_up_to_date()) return;
        if ((invite.mode == "KOTH" || invite.mode == "CREW") && !invite.room_id.empty()) {
            m_lobby_client.send_koth_join(invite.room_id);
            m_lobby.active_tab = ui::MainTab::Koth;
        } else if (!invite.game.empty()) {
            // Try joining matching open host first
            bool joined_host = false;
            for (const auto& h : m_lobby.open_hosts) {
                if (h.host_name == invite.from_name || (!invite.from_id.empty() && h.host_id == invite.from_id)) {
                    m_lobby_client.send_host_join(h.host_id);
                    joined_host = true;
                    break;
                }
            }
            if (!joined_host) {
                m_lobby.active_tab = ui::MainTab::Channels;
                m_lobby.channel_lobby_open = false;
                std::snprintf(m_lobby.channel_search, sizeof(m_lobby.channel_search), "%s", invite.game.c_str());
            }
        }
        m_lobby.pending_invite.active = false;
    };
    lobby_cb.on_refresh_rankings = [this]() {
        m_lobby_client.send_rankings_list();
    };
    lobby_cb.on_report_1v1_result = [this](const std::string& game, const std::string& winner, const std::string& loser) {
        m_lobby_client.send_match_result(game, winner, loser, "ONLINE");
        m_lobby.post_match_report.active = false;
        push_system_chat("Match result saved: " + winner + " beat " + loser + " (" + game + ").");
    };
    lobby_cb.on_tourney_create = [this, ensure_up_to_date](const std::string& name, const std::string& game, int max_players, int delay, const std::string& mode) {
        if (!ensure_up_to_date()) return;
        m_lobby_client.send_tourney_create(name, game, max_players, delay, mode);
    };
    lobby_cb.on_tourney_join = [this, ensure_up_to_date](const std::string& id) {
        if (!ensure_up_to_date()) return;
        m_lobby_client.send_tourney_join(id);
    };
    lobby_cb.on_tourney_leave = [this]() {
        m_lobby_client.send_tourney_leave();
    };
    lobby_cb.on_tourney_start = [this]() {
        m_lobby_client.send_tourney_start();
    };
    lobby_cb.on_tourney_start_match = [this, ensure_up_to_date](int r, int m) {
        if (!ensure_up_to_date()) return;
        m_lobby_client.send_tourney_start_match(r, m);
    };
    lobby_cb.on_tourney_report = [this](int r, int m, const std::string& winner) {
        m_lobby_client.send_tourney_report(r, m, winner);
    };
    lobby_cb.on_voice_join_toggle = [this]() {
        if (m_voice.is_active()) {
            m_voice.stop();
            m_lobby.voice.active = false;
            return;
        }
        if (m_lobby.profile.server_host.empty()) {
            push_system_chat("Cannot join voice: server host is empty.");
            return;
        }
        std::string room_key = "__global__";
        std::string label = "Chat Geral";
        if (m_lobby.active_tab == ui::MainTab::Channels && m_lobby.channel_lobby_open && !m_lobby.channel_lobby_game.empty()) {
            const std::string gstem = std::filesystem::path(m_lobby.channel_lobby_game).stem().string();
            if (!gstem.empty()) {
                room_key = "chan:" + gstem;
                label = gstem;
            }
        } else if (m_lobby.match_room.active && !m_lobby.match_room.host_name.empty()) {
            room_key = m_lobby.match_room.host_name;
            label = m_lobby.match_room.host_name;
        }
        if (m_voice.start(m_lobby.profile.server_host, 7006, room_key, m_lobby.profile.nickname)) {
            m_lobby.voice.room_label = label;
            m_lobby.voice.active = true;
        }
    };
    lobby_cb.on_koth_create = [this, ensure_up_to_date](const std::string& game, const std::string& /*rom_path*/, int delay, const std::string& mode, int max_players, bool crew_mode) {
        if (!ensure_up_to_date()) return;
        std::string rhash;
        if (const auto* cfg = m_emulators.find_by_id("bsnes")) {
            rhash = m_emulators.compute_rom_hash(*cfg, game);
        }
        m_lobby_client.send_koth_create(game, delay, mode, max_players, rhash, crew_mode);
    };
    lobby_cb.on_koth_join = [this, ensure_up_to_date](const ui::KothRoomSummary& room) {
        if (!ensure_up_to_date()) return;
        if (const auto* cfg = m_emulators.find_by_id("bsnes")) {
            std::string reason;
            if (!m_emulators.is_rom_compatible(*cfg, room.game, &reason, room.rom_hash)) {
                push_system_chat("Cannot join KOTH room: " + reason);
                return;
            }
        }
        m_lobby_client.send_koth_join(room.id);
    };
    lobby_cb.on_koth_leave = [this]() {
        m_lobby_client.send_koth_leave();
    };
    lobby_cb.on_koth_skip = [this]() {
        m_lobby_client.send_koth_skip();
    };
    lobby_cb.on_koth_set_team = [this](const std::string& team) {
        m_lobby_client.send_koth_set_team(team);
    };
    lobby_cb.on_koth_crew_reset = [this]() {
        m_lobby_client.send_koth_crew_reset();
    };
    lobby_cb.on_koth_start = [this, ensure_up_to_date]() {
        if (!ensure_up_to_date()) return;
        m_lobby_client.send_koth_start();
    };
    lobby_cb.on_koth_report = [this](const std::string& winner, bool host_override) {
        m_lobby_client.send_koth_report(winner, host_override);
    };
    lobby_cb.on_koth_chat = [this](const std::string& text) {
        m_lobby_client.send_koth_chat(text);
    };

    ui::ModalCallbacks modal_cb;
    modal_cb.on_theme_changed = [this](int theme_idx) {
        ui::apply_imgui_theme(ui::get_theme(theme_idx));
        save_persisted_profile(m_lobby.profile);
    };
    modal_cb.on_profile_saved = [this]() {
        m_voice.set_ptt_vk(m_lobby.profile.voice_ptt_vk);
        m_voice.set_devices(m_lobby.profile.voice_input_device, m_lobby.profile.voice_output_device);
        save_persisted_profile(m_lobby.profile);
        m_lobby_client.send_profile_update(m_lobby);
    };
    modal_cb.on_exit_app = [this]() {
        m_running = false;
    };
    modal_cb.on_sync_rompack = lobby_cb.on_sync_rompack;
    modal_cb.on_close_spectate = [this]() {
        stop_spectate();
    };
    modal_cb.on_send_challenge = [this, ensure_up_to_date](const ui::ChallengeDraft& draft) {
        if (!ensure_up_to_date()) return;
        m_pending_runahead = std::clamp(draft.runahead_frames, 0, std::clamp(draft.delay_frames, 0, 3));
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_challenge(draft);
        }
        push_system_chat(
            "Challenge sent to " + draft.target_player_name +
            " [" + draft.emulator_id + " • " + draft.game_name + "]."
        );
    };
    modal_cb.on_accept_challenge = [this, ensure_up_to_date](const ui::IncomingChallenge& inc) {
        if (!ensure_up_to_date()) {
            if (m_lobby_client.is_connected()) {
                m_lobby_client.send_challenge_response(inc, false, "Needs to update client.");
            }
            return;
        }
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_challenge_response(inc, true);
        }
        m_pending_runahead = std::clamp(inc.runahead_frames, 0, std::clamp(inc.delay_frames, 0, 3));
        push_system_chat("Accepted challenge from " + inc.challenger_name + " (" + inc.emulator + " - " + inc.game + ").");
    };
    modal_cb.on_decline_challenge = [this]() {
        std::string reason;
        const auto& inc = m_lobby.incoming_challenge;
        if (const auto* cfg = m_emulators.find_by_id(inc.emulator)) {
            std::string rom_err;
            if (!m_emulators.is_rom_compatible(*cfg, inc.game, &rom_err, inc.rom_hash)) {
                reason = rom_err.empty() ? ("Missing ROM (" + inc.game + ").") : rom_err;
            }
        }
        if (m_lobby_client.is_connected()) {
            m_lobby_client.send_challenge_response(inc, false, reason);
        }
        const int lang = m_lobby.profile.language_idx;
        push_system_chat(reason.empty()
            ? std::string(ui::tr(lang, "Declined incoming challenge.", "Desafio recusado.", "Desafío rechazado."))
            : (std::string(ui::tr(lang, "Declined challenge: ", "Desafio recusado: ", "Desafío rechazado: ")) + reason));
    };
    modal_cb.on_play_replay = [this](const ui::ReplayEntry& rep) {
        const auto* cfg = m_emulators.find_by_id("bsnes");
        if (!cfg) {
            push_system_chat("bsnes emulator is not configured.");
            return;
        }
        std::string rom_path;
        if (!m_emulators.has_rom_for_game(*cfg, rep.game, &rom_path)) {
            push_system_chat("Cannot play replay: ROM not found for '" + rep.game + "'.");
            return;
        }
        if (rep.file_path.empty() || !std::filesystem::exists(rep.file_path)) {
            push_system_chat("Cannot play replay: file not found.");
            return;
        }
        std::string err;
        const std::string extra = "--replay=\"" + rep.file_path + "\"";
        if (m_emulators.launch_offline(*cfg, rom_path, err, nullptr, extra)) {
            push_system_chat("Playing replay: " + rep.p1_name + " vs " + rep.p2_name + " (" + rep.game + ").");
        } else {
            push_system_chat("Replay launch failed: " + err);
        }
    };
    modal_cb.on_launch_offline = [this](const std::string& emu_id, const std::string& rom_path) {
        const auto* cfg = m_emulators.find_by_id(emu_id);
        if (!cfg) {
            push_system_chat("Emulator not found: " + emu_id);
            return;
        }
        std::string err;
        std::string extra_args;
        if (!rom_path.empty()) {
            std::error_code ec;
            const auto rep_dir = core::speedruns_file_path().parent_path() / "replays";
            std::filesystem::create_directories(rep_dir, ec);
            auto safe_part = [](const std::string& s) {
                std::string out;
                for (char c : s) {
                    if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') out.push_back(c);
                    else if (c == ' ') out.push_back('_');
                }
                if (out.size() > 28) out.resize(28);
                return out.empty() ? std::string("game") : out;
            };
            const std::time_t now_t = std::time(nullptr);
            std::tm tm_now{};
#ifdef _WIN32
            localtime_s(&tm_now, &now_t);
#else
            localtime_r(&now_t, &tm_now);
#endif
            char ts_buf[32] = {};
            std::snprintf(ts_buf, sizeof(ts_buf), "%04d%02d%02d_%02d%02d%02d",
                tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
            const std::string gstem = std::filesystem::path(rom_path).stem().string();
            const std::string rep_path = (rep_dir / (std::string(ts_buf) + "_" + safe_part(gstem) + "_" + safe_part(m_lobby.profile.nickname) + "_Offline.sbrep")).string();
            extra_args = "--replay-out=\"" + rep_path + "\" --netplay-p1=\"" + m_lobby.profile.nickname + "\" --netplay-p2=\"Offline\"";
        }
        if (m_emulators.launch_offline(*cfg, rom_path, err, nullptr, extra_args)) {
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
            std::string rhash;
            if (const auto* cfg = m_emulators.find_by_id("bsnes")) {
                const std::string& cand = !draft.rom_path.empty() ? draft.rom_path : draft.game_name;
                rhash = m_emulators.compute_rom_hash(*cfg, cand);
            }
            m_lobby_client.send_host_open(draft.game_name, draft.delay_frames, m_lobby.match_room.mode, rhash);
        } else {
            m_lobby.open_hosts.insert(
                m_lobby.open_hosts.begin(),
                ui::HostedRoom{"self", m_lobby.profile.nickname, draft.game_name, draft.delay_frames, true, ""}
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
    if (!m_lobby.profile.challenge_sound) return;
    if (m_audio_device == 0 || !m_challenge_wav_buf || m_challenge_wav_len == 0) return;
    SDL_ClearQueuedAudio(m_audio_device);
    SDL_QueueAudio(m_audio_device, m_challenge_wav_buf, m_challenge_wav_len);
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
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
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
            m_lobby_client.send_match_chat(msg, m_spectating_p1);
        }
    }
#endif
}

void Application::start_spectate(const ui::LiveMatch& match) {
    static auto last_launch = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (last_launch != std::chrono::steady_clock::time_point{} &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_launch).count() < 1500) {
        return;
    }
    const auto* cfg = m_emulators.find_by_id(match.emulator);
    if (!cfg) {
        push_system_chat("Cannot spectate: emulator '" + match.emulator + "' is not configured.");
        return;
    }
    std::string rom_err;
    if (!m_emulators.is_rom_compatible(*cfg, match.game, &rom_err)) {
        push_system_chat("Cannot spectate (" + match.game + "): " + rom_err);
        return;
    }

    core::NetplayLaunchParams params;
    params.spectate_mode = true;
    params.rom_path = m_emulators.find_rom_for_game(*cfg, match.game);
    params.server_host = m_lobby.profile.server_host;
    params.p1_name = match.p1_name;
    params.p2_name = match.p2_name;
    params.viewer_name = m_lobby.profile.nickname;

    std::string err;
    void* spawned = nullptr;
    if (m_emulators.launch_netplay(*cfg, params, err, &spawned)) {
        if (m_spectate_emu_process) {
            core::EmulatorRegistry::poll_process_exited(m_spectate_emu_process);
#ifdef _WIN32
            if (m_spectate_emu_process) {
                CloseHandle(static_cast<HANDLE>(m_spectate_emu_process));
                m_spectate_emu_process = nullptr;
            }
#endif
        }
        if (!m_spectating_p1.empty() && m_spectating_p1 != match.p1_name) {
            m_lobby_client.send_spectate_leave();
        }
        m_spectate_emu_process = spawned;
        m_spectating_p1 = match.p1_name;
        open_chat_bridge(7030);
        m_lobby_client.send_spectate_join(match.p1_name);
        if (!m_lobby.profile.server_host.empty() && !match.p1_name.empty()) {
            m_voice.start(m_lobby.profile.server_host, 7006, match.p1_name, m_lobby.profile.nickname);
            m_lobby.voice.room_label = match.p1_name + " vs " + match.p2_name;
        }
        last_launch = now;
        push_system_chat("Opening bsnes to spectate " + match.p1_name + " vs " + match.p2_name + " (" + match.game + ")...");
    } else {
        push_system_chat("Failed to launch bsnes spectate: " + err);
    }
}

void Application::stop_spectate() {}

void Application::poll_spectate() {}

} // namespace client
