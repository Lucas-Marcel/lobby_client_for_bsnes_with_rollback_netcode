#pragma once

#include <functional>
#include <string>

#include "core/EmulatorRegistry.hpp"
#include "ui/LobbyState.hpp"
#include "ui/TextureAtlas.hpp"
#include "ui/Theme.hpp"

namespace client::ui {

struct LobbyCallbacks {
    std::function<void()> on_play_offline;
    std::function<void()> on_open_input_settings;
    std::function<void(const std::string& rom_path, const std::string& game_name, bool speedrun_mode)> on_launch_rom_offline;
    std::function<void(const std::string& game_name)> on_host_match;
    std::function<void()> on_cancel_host;
    std::function<void(const HostedRoom&)> on_join_host;
    std::function<void(const std::string&)> on_send_room_chat;
    std::function<void()> on_start_match_room;
    std::function<void()> on_leave_match_room;
    std::function<void(int)> on_room_delay_changed;
    std::function<void(const std::string&)> on_room_mode_changed;
    std::function<void()> on_trigger_incoming_challenge;
    std::function<void(const LiveMatch&)> on_watch_match;
    std::function<void(const std::string&)> on_send_chat;
    std::function<void(const std::string& channel, const std::string&)> on_send_channel_chat;
    std::function<void(const std::string& channel)> on_channel_changed;
    std::function<void(int)> on_language_changed;
    std::function<void(bool)> on_status_changed;
    std::function<void()> on_sync_rompack;
    std::function<void()> on_save_speedruns;
    std::function<void(const SpeedrunEntry& entry)> on_submit_speedrun;
    std::function<void()> on_refresh_speedruns;
    std::function<void(const std::string& game, const std::string& rom_path, int delay, const std::string& mode, int max_players)> on_koth_create;
    std::function<void(const KothRoomSummary&)> on_koth_join;
    std::function<void()> on_koth_leave;
    std::function<void()> on_koth_skip;
    std::function<void()> on_koth_start;
    std::function<void(const std::string& winner, bool host_override)> on_koth_report;
    std::function<void(const std::string& text)> on_koth_chat;
    std::function<void(bool muted)> on_voice_toggle_mic;
    std::function<void(bool deafened)> on_voice_toggle_deafen;
    std::function<void(bool ptt)> on_voice_toggle_ptt;
    std::function<void(float volume)> on_voice_volume_changed;
    std::function<void()> on_voice_leave;
    std::function<void()> on_voice_join_toggle;
};

/// Draws a clean player initials badge at `pos` with `size`.
void draw_player_badge(ImDrawList* dl, ImVec2 pos, ImVec2 size, const std::string& name, int color_idx, const ThemePalette& theme);

/// Draws a country flag texture (or fallback badge) at `pos` with `size`.
void draw_country_flag(ImDrawList* dl, const TextureAtlas& atlas, ImVec2 pos, ImVec2 size, const std::string& country, const ThemePalette& theme);

/// Draws 4-bar connection strength indicator based on ping_ms.
void draw_connection_bars(ImDrawList* dl, ImVec2 pos, int ping_ms, const ThemePalette& theme);

/// Renders the lobby dashboard with top icon bar, SNES ROM thumbnail carousel, and 3-column layout.
void render_lobby_dashboard(
    LobbyState& state,
    const core::EmulatorRegistry& registry,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    const LobbyCallbacks& callbacks
);

} // namespace client::ui
