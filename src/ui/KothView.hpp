#pragma once

#include <string>

#include "ui/LobbyState.hpp"
#include "ui/LobbyView.hpp"
#include "ui/TextureAtlas.hpp"
#include "ui/Theme.hpp"

namespace client::ui {

/// Renders the King of the Hill (KOTH / Online Arcade) room browser and active queue room.
void render_koth_view(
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
