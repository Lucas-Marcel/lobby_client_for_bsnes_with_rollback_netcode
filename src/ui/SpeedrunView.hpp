#pragma once

#include <string>

#include "ui/LobbyState.hpp"
#include "ui/LobbyView.hpp"
#include "ui/TextureAtlas.hpp"
#include "ui/Theme.hpp"

namespace client::ui {

/// Renders the local Speedrun area (Timer + Splits, Leaderboard by game/category, and Personal Bests).
void render_speedrun_view(
    LobbyState& state,
    const std::string& selected_rom_title,
    const std::string& selected_rom_path,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    const LobbyCallbacks& callbacks,
    float ui_scale,
    float gap,
    bool is_widescreen
);

} // namespace client::ui
