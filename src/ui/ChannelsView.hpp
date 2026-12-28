#pragma once

#include <string>
#include <vector>

#include "ui/LobbyView.hpp"

namespace client::ui {

struct ChannelRomItem {
    std::string title;
    std::string full_path;
};

/// Renders the Fightcade 2-inspired visual Game Channels browser grid.
void render_channels_view(
    LobbyState& state,
    const std::vector<ChannelRomItem>& all_roms,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    const LobbyCallbacks& callbacks,
    float ui_scale,
    float gap
);

} // namespace client::ui
