#pragma once

#include <imgui.h>
#include <array>
#include <cstdint>
#include <string_view>

namespace client::ui {

enum class ThemeId : int {
    AntigravityDark = 0,
    SlateTeal       = 1,
    ArmorSlate      = 2,
    CrimsonObsidian = 3,
    LightWhite      = 4,
    SteelGray       = 5,
    Count           = 6
};

struct ThemePalette {
    const char* key;
    const char* display_name;

    ImVec4 bg;
    ImVec4 text;
    ImVec4 sub;
    ImVec4 muted;
    ImVec4 accent;
    ImVec4 green;
    ImVec4 red;
    ImVec4 border;
    ImVec4 sel_bg;
    ImVec4 hover_bg;
    ImVec4 bar_bg;
    ImVec4 panel_bg;
    ImVec4 card_bg;
    ImVec4 input_hover_bg;
    ImVec4 input_focus_bg;
    ImVec4 scroll_track;
    ImVec4 scroll_thumb;
};

/// Returns the palette for one of the 6 built-in themes (clamped to valid range).
const ThemePalette& get_theme(int index);

/// Returns all 6 built-in theme palettes.
const std::array<ThemePalette, 6>& get_all_themes();

/// Applies the given theme palette and rounded-corner styling to Dear ImGui.
void apply_imgui_theme(const ThemePalette& theme);

/// Helper to convert 0..255 RGBA to ImU32.
inline ImU32 to_imu32(const ImVec4& c, float alpha_mul = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * alpha_mul));
}

} // namespace client::ui
