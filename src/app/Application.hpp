#pragma once

#include <SDL.h>
#include <cstdint>
#include <memory>
#include <string>

#include "core/CoreHost.hpp"
#include "core/EmulatorRegistry.hpp"
#include "netcode/AutoUpdater.hpp"
#include "netcode/LobbyClient.hpp"
#include "netcode/RollbackSession.hpp"
#include "netcode/RomPackSync.hpp"
#include "ui/LobbyState.hpp"
#include "ui/TextureAtlas.hpp"

namespace client {

/// Main application controller managing the SDL2 window, Dear ImGui UI,
/// core host, and rollback session.
class Application {
public:
    Application();
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    /// Initializes SDL2, Dear ImGui, audio alerts, and lobby preview state.
    bool init(const std::string& title, int width, int height);

    /// Runs the main 60 Hz client loop until the user quits.
    int run();

private:
    void handle_events();
    void update(double dt_seconds);
    void render();
    void play_challenge_sound();
    void push_system_chat(const std::string& text);
    void open_chat_bridge(int local_port);
    void close_chat_bridge();
    void poll_chat_bridge();
    void start_spectate(const ui::LiveMatch& match);
    void stop_spectate();
    void poll_spectate();

    uintptr_t m_chat_bridge_sock = ~static_cast<uintptr_t>(0);
    int m_chat_bsnes_port = 7020;
    bool m_opponent_already_disconnected = false;
    int m_pending_runahead = -1;

    SDL_Window* m_window = nullptr;
    SDL_Renderer* m_renderer = nullptr;
    bool m_running = false;
    bool m_imgui_initialized = false;

    SDL_AudioDeviceID m_audio_device = 0;
    uint8_t* m_challenge_wav_buf = nullptr;
    uint32_t m_challenge_wav_len = 0;

    ui::LobbyState m_lobby;
    ui::TextureAtlas m_textures;
    core::EmulatorRegistry m_emulators;
    netcode::LobbyClient m_lobby_client;
    netcode::AutoUpdater m_updater;
    netcode::RomPackSync m_rompack_sync;
    bool m_update_prompted = false;
    void* m_active_emu_process = nullptr;
    void* m_offline_emu_process = nullptr;
    bool m_offline_emu_speedrun_active = false;
    bool m_sr_f9_was_down = false;
    bool m_sr_f10_was_down = false;
    bool m_sr_f11_was_down = false;
    std::unique_ptr<CoreHost> m_core;
    std::unique_ptr<RollbackSession> m_netcode;
};

} // namespace client
