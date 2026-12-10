#pragma once

#include <functional>
#include <string>

#include "core/EmulatorRegistry.hpp"
#include "netcode/AutoUpdater.hpp"
#include "ui/LobbyState.hpp"
#include "ui/TextureAtlas.hpp"
#include "ui/Theme.hpp"

namespace client::ui {

struct ModalCallbacks {
    std::function<void(int theme_idx)> on_theme_changed;
    std::function<void(const ChallengeDraft&)> on_send_challenge;
    std::function<void(const IncomingChallenge&)> on_accept_challenge;
    std::function<void()> on_decline_challenge;
    std::function<void(const ReplayEntry&)> on_play_replay;
    std::function<void(const std::string& emu_id, const std::string& rom_path)> on_launch_offline;
    std::function<void(const HostDraft&)> on_confirm_host;
    std::function<void()> on_profile_saved;
    std::function<void()> on_close_spectate;
    std::function<void()> on_exit_app;
    std::function<void()> on_sync_rompack;
};

/// Renders whichever modal is currently active in `state.active_modal`.
void render_active_modal(
    LobbyState& state,
    core::EmulatorRegistry& registry,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    const ModalCallbacks& callbacks,
    netcode::AutoUpdater* updater = nullptr
);

} // namespace client::ui
