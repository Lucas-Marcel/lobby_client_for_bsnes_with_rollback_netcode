#include "ui/Theme.hpp"

#include <algorithm>

namespace client::ui {

namespace {

constexpr ImVec4 rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
}

const std::array<ThemePalette, 6> kThemes = {{
    // 0: Antigravity Dark
    {
        "antigravity", "Antigravity Dark",
        rgba(12, 12, 12),     // bg
        rgba(243, 244, 246),  // text
        rgba(156, 163, 175),  // sub
        rgba(100, 116, 139),  // muted
        rgba(203, 213, 225),  // accent
        rgba(34, 197, 94),    // green
        rgba(239, 68, 68),    // red
        rgba(38, 38, 38),     // border
        rgba(42, 42, 42),     // sel_bg
        rgba(37, 37, 37),     // hover_bg
        rgba(12, 12, 12),     // bar_bg
        rgba(16, 16, 16),     // panel_bg
        rgba(26, 26, 26),     // card_bg
        rgba(32, 32, 32),     // input_hover_bg
        rgba(37, 37, 37),     // input_focus_bg
        rgba(26, 26, 26),     // scroll_track
        rgba(48, 48, 48)      // scroll_thumb
    },
    // 1: Classic Slate Teal
    {
        "slate_teal", "Classic Slate Teal",
        rgba(16, 26, 33),     // bg
        rgba(226, 233, 237),  // text
        rgba(174, 187, 196),  // sub
        rgba(120, 140, 155),  // muted
        rgba(104, 202, 251),  // accent
        rgba(79, 183, 113),   // green
        rgba(239, 68, 68),    // red
        rgba(52, 74, 88),     // border
        rgba(34, 75, 96),     // sel_bg
        rgba(30, 48, 58),     // hover_bg
        rgba(13, 21, 27),     // bar_bg
        rgba(20, 32, 40),     // panel_bg
        rgba(26, 42, 52),     // card_bg
        rgba(33, 52, 64),     // input_hover_bg
        rgba(38, 60, 74),     // input_focus_bg
        rgba(41, 61, 71),     // scroll_track
        rgba(64, 87, 98)      // scroll_thumb
    },
    // 2: Armor Slate
    {
        "armor_slate", "Armor Slate",
        rgba(27, 31, 40),     // bg
        rgba(240, 242, 246),  // text
        rgba(165, 171, 184),  // sub
        rgba(110, 118, 134),  // muted
        rgba(224, 122, 95),   // accent
        rgba(72, 199, 116),   // green
        rgba(197, 38, 35),    // red
        rgba(58, 63, 76),     // border
        rgba(87, 67, 58),     // sel_bg
        rgba(52, 57, 70),     // hover_bg
        rgba(27, 31, 40),     // bar_bg
        rgba(43, 46, 53),     // panel_bg
        rgba(40, 44, 55),     // card_bg
        rgba(50, 55, 68),     // input_hover_bg
        rgba(58, 63, 76),     // input_focus_bg
        rgba(34, 38, 48),     // scroll_track
        rgba(68, 74, 90)      // scroll_thumb
    },
    // 3: Crimson Obsidian
    {
        "crimson", "Crimson Obsidian",
        rgba(14, 11, 14),     // bg
        rgba(244, 240, 243),  // text
        rgba(172, 158, 166),  // sub
        rgba(118, 100, 110),  // muted
        rgba(244, 63, 94),    // accent
        rgba(52, 211, 153),   // green
        rgba(239, 68, 68),    // red
        rgba(62, 42, 52),     // border
        rgba(92, 36, 50),     // sel_bg
        rgba(44, 32, 38),     // hover_bg
        rgba(14, 11, 14),     // bar_bg
        rgba(22, 17, 21),     // panel_bg
        rgba(32, 25, 30),     // card_bg
        rgba(40, 30, 36),     // input_hover_bg
        rgba(48, 34, 42),     // input_focus_bg
        rgba(30, 22, 26),     // scroll_track
        rgba(72, 46, 58)      // scroll_thumb
    },
    // 4: Light White
    {
        "light_white", "Light White",
        rgba(248, 250, 252),  // bg
        rgba(15, 23, 42),     // text
        rgba(71, 85, 105),    // sub
        rgba(100, 116, 139),  // muted
        rgba(37, 99, 235),    // accent
        rgba(22, 163, 74),    // green
        rgba(220, 38, 38),    // red
        rgba(203, 213, 225),  // border
        rgba(219, 234, 254),  // sel_bg
        rgba(226, 232, 240),  // hover_bg
        rgba(241, 245, 249),  // bar_bg
        rgba(255, 255, 255),  // panel_bg
        rgba(241, 245, 249),  // card_bg
        rgba(226, 232, 240),  // input_hover_bg
        rgba(255, 255, 255),  // input_focus_bg
        rgba(226, 232, 240),  // scroll_track
        rgba(148, 163, 184)   // scroll_thumb
    },
    // 5: Steel Gray
    {
        "steel_gray", "Steel Gray",
        rgba(54, 57, 63),     // bg
        rgba(242, 243, 245),  // text
        rgba(185, 187, 190),  // sub
        rgba(142, 146, 151),  // muted
        rgba(148, 163, 184),  // accent
        rgba(34, 197, 94),    // green
        rgba(239, 68, 68),    // red
        rgba(79, 84, 92),     // border
        rgba(79, 84, 92),     // sel_bg
        rgba(64, 68, 75),     // hover_bg
        rgba(47, 49, 54),     // bar_bg
        rgba(54, 57, 63),     // panel_bg
        rgba(64, 68, 75),     // card_bg
        rgba(72, 76, 84),     // input_hover_bg
        rgba(79, 84, 92),     // input_focus_bg
        rgba(47, 49, 54),     // scroll_track
        rgba(92, 97, 105)     // scroll_thumb
    }
}};

} // namespace

const ThemePalette& get_theme(int index) {
    return kThemes[std::clamp(index, 0, static_cast<int>(kThemes.size()) - 1)];
}

const std::array<ThemePalette, 6>& get_all_themes() {
    return kThemes;
}

void apply_imgui_theme(const ThemePalette& t) {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding    = 12.0f;
    style.ChildRounding     = 10.0f;
    style.FrameRounding     = 8.0f;
    style.PopupRounding     = 10.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding      = 6.0f;
    style.TabRounding       = 8.0f;
    style.CircleTessellationMaxError = 0.10f;
    style.WindowBorderSize  = 1.0f;
    style.ChildBorderSize   = 1.0f;
    style.PopupBorderSize   = 1.0f;
    style.FrameBorderSize   = 1.0f;
    style.WindowPadding     = ImVec2(14.0f, 12.0f);
    style.FramePadding      = ImVec2(10.0f, 4.0f);
    style.ButtonTextAlign   = ImVec2(0.5f, 0.28f);
    style.ItemSpacing       = ImVec2(8.0f, 8.0f);
    style.ScrollbarSize     = 10.0f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                 = t.text;
    c[ImGuiCol_TextDisabled]         = t.muted;
    c[ImGuiCol_WindowBg]             = t.bg;
    c[ImGuiCol_ChildBg]              = t.panel_bg;
    c[ImGuiCol_PopupBg]              = t.panel_bg;
    c[ImGuiCol_Border]               = t.border;
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]              = t.card_bg;
    c[ImGuiCol_FrameBgHovered]       = t.input_hover_bg;
    c[ImGuiCol_FrameBgActive]        = t.input_focus_bg;
    c[ImGuiCol_TitleBg]              = t.bar_bg;
    c[ImGuiCol_TitleBgActive]        = t.bar_bg;
    c[ImGuiCol_TitleBgCollapsed]     = t.bar_bg;
    c[ImGuiCol_MenuBarBg]            = t.bar_bg;
    c[ImGuiCol_ScrollbarBg]          = t.scroll_track;
    c[ImGuiCol_ScrollbarGrab]        = t.scroll_thumb;
    c[ImGuiCol_ScrollbarGrabHovered] = t.hover_bg;
    c[ImGuiCol_ScrollbarGrabActive]  = t.sel_bg;
    c[ImGuiCol_CheckMark]            = t.accent;
    c[ImGuiCol_SliderGrab]           = t.accent;
    c[ImGuiCol_SliderGrabActive]     = t.text;
    c[ImGuiCol_Button]               = t.card_bg;
    c[ImGuiCol_ButtonHovered]        = t.hover_bg;
    c[ImGuiCol_ButtonActive]         = t.sel_bg;
    c[ImGuiCol_Header]               = t.sel_bg;
    c[ImGuiCol_HeaderHovered]        = t.hover_bg;
    c[ImGuiCol_HeaderActive]         = t.sel_bg;
    c[ImGuiCol_Separator]            = t.border;
    c[ImGuiCol_SeparatorHovered]     = t.accent;
    c[ImGuiCol_SeparatorActive]      = t.accent;
    c[ImGuiCol_Tab]                  = t.card_bg;
    c[ImGuiCol_TabHovered]           = t.hover_bg;
    c[ImGuiCol_TabActive]            = t.sel_bg;
    c[ImGuiCol_ModalWindowDimBg]     = ImVec4(0.0f, 0.0f, 0.0f, 0.62f);
}

} // namespace client::ui
