#include "ui/LobbyView.hpp"
#include "ui/ChannelsView.hpp"
#include "ui/I18n.hpp"
#include "ui/KothView.hpp"
#include "ui/SpeedrunView.hpp"
#include "core/AppVersion.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <cstdlib>
#endif

namespace client::ui {

namespace {

bool icon_button(
    const char* id,
    SDL_Texture* tex,
    const char* label,
    const char* tooltip,
    const ThemePalette& theme,
    bool active = false,
    float ui_scale = 1.0f
) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 icon_sz(std::round(48.0f * ui_scale), std::round(48.0f * ui_scale));
    const ImVec2 hit_sz(std::round(84.0f * ui_scale), std::round(68.0f * ui_scale));
    const bool clicked = ImGui::InvisibleButton(id, hit_sz);
    const bool hovered = ImGui::IsItemHovered();

    const float icon_x = p0.x + (hit_sz.x - icon_sz.x) * 0.5f;
    const float icon_y = p0.y + 2.0f * ui_scale;
    if (active || hovered) {
        const ImU32 bg = active ? to_imu32(theme.sel_bg) : to_imu32(theme.hover_bg);
        const ImVec2 hl0(icon_x - 4.0f * ui_scale, icon_y - 2.0f * ui_scale);
        const ImVec2 hl1(icon_x + icon_sz.x + 4.0f * ui_scale, icon_y + icon_sz.y + 2.0f * ui_scale);
        dl->AddRectFilled(hl0, hl1, bg, 8.0f * ui_scale);
        dl->AddRect(hl0, hl1, to_imu32(theme.accent), 8.0f * ui_scale);
    }

    if (tex) {
        const ImU32 tint = (active || hovered) ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 255, 255, 215);
        dl->AddImage(
            reinterpret_cast<ImTextureID>(tex),
            ImVec2(icon_x, icon_y),
            ImVec2(icon_x + icon_sz.x, icon_y + icon_sz.y),
            ImVec2(0.0f, 0.0f),
            ImVec2(1.0f, 1.0f),
            tint
        );
    }

    if (label && label[0] != '\0') {
        const ImVec2 ts = ImGui::CalcTextSize(label);
        const ImU32 txt_col = (active || hovered) ? to_imu32(theme.text) : to_imu32(theme.sub);
        dl->AddText(
            ImVec2(p0.x + (hit_sz.x - ts.x) * 0.5f, p0.y + std::round(52.0f * ui_scale)),
            txt_col,
            label
        );
    }

    if (hovered && tooltip && tooltip[0] != '\0') {
        ImGui::SetTooltip("%s", tooltip);
    }
    return clicked;
}

bool help_icon_button(
    const char* id,
    const char* label,
    const char* tooltip,
    const ThemePalette& theme,
    bool active = false,
    float ui_scale = 1.0f
) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 icon_sz(std::round(48.0f * ui_scale), std::round(48.0f * ui_scale));
    const ImVec2 hit_sz(std::round(76.0f * ui_scale), std::round(68.0f * ui_scale));
    const bool clicked = ImGui::InvisibleButton(id, hit_sz);
    const bool hovered = ImGui::IsItemHovered();

    const float icon_x = p0.x + (hit_sz.x - icon_sz.x) * 0.5f;
    const float icon_y = p0.y + 2.0f * ui_scale;
    if (active || hovered) {
        const ImU32 bg = active ? to_imu32(theme.sel_bg) : to_imu32(theme.hover_bg);
        const ImVec2 hl0(icon_x - 4.0f * ui_scale, icon_y - 2.0f * ui_scale);
        const ImVec2 hl1(icon_x + icon_sz.x + 4.0f * ui_scale, icon_y + icon_sz.y + 2.0f * ui_scale);
        dl->AddRectFilled(hl0, hl1, bg, 8.0f * ui_scale);
        dl->AddRect(hl0, hl1, to_imu32(theme.accent), 8.0f * ui_scale);
    }

    const ImVec2 center(icon_x + icon_sz.x * 0.5f, icon_y + icon_sz.y * 0.5f);
    const float radius = std::round(17.0f * ui_scale);
    const ImU32 circle_fill = (active || hovered) ? to_imu32(theme.accent) : IM_COL32(45, 52, 64, 230);
    const ImU32 circle_border = (active || hovered) ? IM_COL32(255, 255, 255, 210) : to_imu32(theme.accent);
    dl->AddCircleFilled(center, radius, circle_fill, 28);
    dl->AddCircle(center, radius, circle_border, 28, std::max(1.5f, 2.0f * ui_scale));

    const float q_font_sz = std::round(22.0f * ui_scale);
    ImFont* font = ImGui::GetFont();
    const ImVec2 qs = font->CalcTextSizeA(q_font_sz, FLT_MAX, 0.0f, "?");
    dl->AddText(
        font,
        q_font_sz,
        ImVec2(center.x - qs.x * 0.5f, center.y - qs.y * 0.5f),
        (active || hovered) ? IM_COL32(18, 22, 28, 255) : IM_COL32(240, 244, 250, 255),
        "?"
    );

    if (label && label[0] != '\0') {
        const ImVec2 ts = ImGui::CalcTextSize(label);
        const ImU32 txt_col = (active || hovered) ? to_imu32(theme.text) : to_imu32(theme.sub);
        dl->AddText(
            ImVec2(p0.x + (hit_sz.x - ts.x) * 0.5f, p0.y + std::round(52.0f * ui_scale)),
            txt_col,
            label
        );
    }

    if (hovered && tooltip && tooltip[0] != '\0') {
        ImGui::SetTooltip("%s", tooltip);
    }
    return clicked;
}

bool carousel_arrow_button(const char* id, ImVec2 size, bool left, const TextureAtlas& atlas, const ThemePalette& theme) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    const ImU32 bg = active ? to_imu32(theme.sel_bg) : (hovered ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg));
    const ImU32 bdr = hovered ? to_imu32(theme.accent) : to_imu32(theme.border);
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), bg, 6.0f);
    dl->AddRect(p0, ImVec2(p0.x + size.x, p0.y + size.y), bdr, 6.0f);

    const float icon_sz = 18.0f;
    const float ix = std::floor(p0.x + (size.x - icon_sz) * 0.5f);
    const float iy = std::floor(p0.y + (size.y - icon_sz) * 0.5f);
    const ImU32 tri_col = hovered ? to_imu32(theme.accent) : to_imu32(theme.text);
    if (SDL_Texture* tex = left ? atlas.icon_arrow_left : atlas.icon_arrow_right) {
        dl->AddImage(
            reinterpret_cast<ImTextureID>(tex),
            ImVec2(ix, iy),
            ImVec2(ix + icon_sz, iy + icon_sz),
            ImVec2(0.0f, 0.0f),
            ImVec2(1.0f, 1.0f),
            tri_col
        );
    }
    return clicked;
}

void draw_player_row(
    LobbyState& state,
    const PlayerInfo& player,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    bool challengeable,
    float ui_scale = 1.0f
) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float row_w = ImGui::GetContentRegionAvail().x;
    const float row_h = std::max(30.0f, std::round(44.0f * ui_scale));

    ImGui::PushID(player.id.c_str());
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##player_row", ImVec2(row_w, row_h));
    const bool hovered = ImGui::IsItemHovered();

    const ImU32 bg_col = hovered
        ? to_imu32(theme.hover_bg)
        : to_imu32(theme.card_bg);
    const ImU32 bdr_col = (hovered && challengeable && !player.is_self)
        ? to_imu32(theme.accent)
        : to_imu32(theme.border);

    dl->AddRectFilled(p0, ImVec2(p0.x + row_w, p0.y + row_h), bg_col, 8.0f * ui_scale);
    dl->AddRect(p0, ImVec2(p0.x + row_w, p0.y + row_h), bdr_col, 8.0f * ui_scale);

    // Initials Badge
    const float av_w = std::round(28.0f * ui_scale);
    const float av_h = std::round(32.0f * ui_scale);
    const ImVec2 av_pos(p0.x + std::round(8.0f * ui_scale), p0.y + (row_h - av_h) * 0.5f);
    draw_player_badge(dl, av_pos, ImVec2(av_w, av_h), player.name, player.avatar_idx, theme);

    // Gap after badge
    const float text_x = av_pos.x + av_w + std::round(10.0f * ui_scale);

    const int lang = state.profile.language_idx;
    bool self_busy = state.match_room.active || state.is_hosting;
    if (!self_busy) {
        for (const auto& sp : state.players) {
            if (sp.is_self && sp.status == PlayerStatus::Playing) {
                self_busy = true;
                break;
            }
        }
    }
    const bool can_challenge_row = challengeable && !player.is_self && !self_busy;

    const float flag_w = std::round(20.0f * ui_scale);
    const float flag_h = std::round(13.0f * ui_scale);
    float left_clip_x = p0.x + row_w - std::round(36.0f * ui_scale);

    // Right side: for other players show [Challenge] + Country Flag + Connection Bars + Ping (ms); for self only Country Flag
    if (!player.is_self) {
        char ping_buf[16];
        if (player.ping_ms > 0) {
            std::snprintf(ping_buf, sizeof(ping_buf), "%dms", player.ping_ms);
        } else {
            std::snprintf(ping_buf, sizeof(ping_buf), "--ms");
        }
        const ImVec2 ping_sz = ImGui::CalcTextSize(ping_buf);
        const float ping_x = p0.x + row_w - ping_sz.x - std::round(8.0f * ui_scale);
        dl->AddText(ImVec2(ping_x, p0.y + (row_h - ping_sz.y) * 0.5f - 1.0f), to_imu32(theme.sub), ping_buf);

        const float bars_x = ping_x - std::round(22.0f * ui_scale);
        draw_connection_bars(dl, ImVec2(bars_x, p0.y + (row_h - 13.0f) * 0.5f), player.ping_ms > 0 ? player.ping_ms : 999, theme);

        const float flag_x = bars_x - std::round(10.0f * ui_scale) - flag_w;
        draw_country_flag(dl, atlas, ImVec2(flag_x, p0.y + (row_h - flag_h) * 0.5f), ImVec2(flag_w, flag_h), player.country, theme);
        left_clip_x = flag_x - std::round(6.0f * ui_scale);

        if (can_challenge_row) {
            const char* chal_lbl = tr(lang, "Challenge", "Desafiar", "Desafiar");
            const float chal_font_sz = std::max(10.0f, std::round(ImGui::GetFontSize() * 0.78f));
            const ImVec2 chal_sz = ImGui::GetFont()->CalcTextSizeA(chal_font_sz, 10000.0f, 0.0f, chal_lbl);
            const float chal_pad_x = std::round(7.0f * ui_scale);
            const float chal_w = chal_sz.x + chal_pad_x;
            const float chal_h = std::max(13.0f, std::round(16.0f * ui_scale));
            const float chal_x = flag_x - std::round(5.0f * ui_scale) - chal_w;
            const float chal_y = p0.y + (row_h - chal_h) * 0.5f;
            dl->AddRectFilled(
                ImVec2(chal_x, chal_y),
                ImVec2(chal_x + chal_w, chal_y + chal_h),
                hovered ? to_imu32(theme.accent) : to_imu32(theme.panel_bg),
                4.0f * ui_scale
            );
            dl->AddRect(
                ImVec2(chal_x, chal_y),
                ImVec2(chal_x + chal_w, chal_y + chal_h),
                hovered ? to_imu32(theme.accent) : to_imu32(theme.border),
                4.0f * ui_scale
            );
            dl->AddText(
                ImGui::GetFont(),
                chal_font_sz,
                ImVec2(chal_x + chal_pad_x * 0.5f, chal_y + (chal_h - chal_sz.y) * 0.5f - 0.5f),
                hovered ? IM_COL32(10, 16, 24, 255) : to_imu32(theme.accent),
                chal_lbl
            );
            left_clip_x = chal_x - std::round(4.0f * ui_scale);
        }
    } else {
        const float flag_x = p0.x + row_w - std::round(8.0f * ui_scale) - flag_w;
        draw_country_flag(dl, atlas, ImVec2(flag_x, p0.y + (row_h - flag_h) * 0.5f), ImVec2(flag_w, flag_h), player.country, theme);
        left_clip_x = flag_x - std::round(6.0f * ui_scale);
    }

    dl->PushClipRect(ImVec2(text_x, p0.y + 1.0f), ImVec2(std::max(text_x + 20.0f, left_clip_x), p0.y + row_h - 1.0f), true);
    dl->AddText(ImVec2(text_x, p0.y + std::round(3.0f * ui_scale)), to_imu32(theme.text), player.name.c_str());

    const char* tag = player.is_self
        ? tr(lang, "(YOU)", "(VOCÊ)", "(TÚ)")
        : (player.status == PlayerStatus::Available
            ? tr(lang, "AVAILABLE", "DISPONÍVEL", "DISPONIBLE")
            : (player.status == PlayerStatus::Playing
                ? tr(lang, "PLAYING", "JOGANDO", "JUGANDO")
                : tr(lang, "UNAVAILABLE", "INDISPONÍVEL", "NO DISPONIBLE")));
    const ImU32 tag_col = player.is_self
        ? to_imu32(theme.accent)
        : (player.status == PlayerStatus::Available ? to_imu32(theme.green) : to_imu32(theme.sub));
    dl->AddText(ImVec2(text_x, p0.y + std::round(21.0f * ui_scale)), tag_col, tag);
    dl->PopClipRect();

    if (challengeable && !player.is_self) {
        if (!self_busy) {
            if (clicked) {
                state.challenge_draft.target_player_id = player.id;
                state.challenge_draft.target_player_name = player.name;
                state.challenge_draft.mode_idx = 0;
                if (state.channel_lobby_open && !state.channel_lobby_game.empty()) {
                    state.challenge_draft.game_name = state.channel_lobby_game;
                    state.challenge_draft.rom_path = state.channel_lobby_rom_path;
                }
                state.active_modal = ModalType::ChallengePlayer;
            }
            if (ImGui::BeginPopupContextItem("player_ctx")) {
                if (ImGui::MenuItem(tr(lang, "Challenge Player", "Desafiar Jogador", "Desafiar Jugador"))) {
                    state.challenge_draft.target_player_id = player.id;
                    state.challenge_draft.target_player_name = player.name;
                    state.challenge_draft.mode_idx = 0;
                    if (state.channel_lobby_open && !state.channel_lobby_game.empty()) {
                        state.challenge_draft.game_name = state.channel_lobby_game;
                        state.challenge_draft.rom_path = state.channel_lobby_rom_path;
                    }
                    state.active_modal = ModalType::ChallengePlayer;
                }
                if (ImGui::MenuItem(tr(lang, "Send DM", "Enviar DM", "Enviar DM"))) {
                    state.dm_target_name = player.name;
                    state.dm_scroll_to_bottom = true;
                    state.active_tab = MainTab::Friends;
                }
                ImGui::EndPopup();
            }
            if (hovered) {
                ImGui::SetTooltip(tr(lang, "Click to challenge %s", "Clique para desafiar %s", "Haz clic para desafiar a %s"), player.name.c_str());
            }
        } else if (hovered) {
            ImGui::SetTooltip("%s", tr(lang,
                "Leave your match room or finish your match before challenging",
                "Saia da sala ou termine a partida antes de desafiar",
                "Sal de la sala o termina la partida antes de desafiar"));
        }
    }

    ImGui::PopID();
}

} // namespace

void draw_player_badge(
    ImDrawList* dl,
    ImVec2 pos,
    ImVec2 size,
    const std::string& name,
    int color_idx,
    const ThemePalette& theme
) {
    static constexpr std::array<ImU32, 8> kBadgeColors = {
        IM_COL32(37, 99, 235, 255),
        IM_COL32(16, 185, 129, 255),
        IM_COL32(217, 119, 6, 255),
        IM_COL32(139, 92, 246, 255),
        IM_COL32(236, 72, 153, 255),
        IM_COL32(6, 182, 212, 255),
        IM_COL32(239, 68, 68, 255),
        IM_COL32(99, 102, 241, 255)
    };
    const int idx = std::abs(color_idx) % static_cast<int>(kBadgeColors.size());
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), kBadgeColors[idx], 6.0f);
    dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), to_imu32(theme.border), 6.0f);

    std::string initials = "?";
    if (!name.empty()) {
        initials = std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(name[0]))));
        if (name.size() > 1) {
            initials += static_cast<char>(std::toupper(static_cast<unsigned char>(name[1])));
        }
    }
    const ImVec2 ts = ImGui::CalcTextSize(initials.c_str());
    dl->AddText(
        ImVec2(pos.x + (size.x - ts.x) * 0.5f, pos.y + (size.y - ts.y) * 0.5f),
        IM_COL32(255, 255, 255, 240),
        initials.c_str()
    );
}

void draw_country_flag(
    ImDrawList* dl,
    const TextureAtlas& atlas,
    ImVec2 pos,
    ImVec2 size,
    const std::string& country,
    const ThemePalette& theme
) {
    if (SDL_Texture* tex = atlas.flag(country)) {
        dl->AddImage(
            reinterpret_cast<ImTextureID>(tex),
            pos,
            ImVec2(pos.x + size.x, pos.y + size.y)
        );
        dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), to_imu32(theme.border), 2.0f);
        return;
    }

    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), to_imu32(theme.card_bg), 2.0f);
    dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), to_imu32(theme.border), 2.0f);
}

void draw_connection_bars(ImDrawList* dl, ImVec2 pos, int ping_ms, const ThemePalette& theme) {
    int active_bars = 4;
    if (ping_ms > 130) active_bars = 1;
    else if (ping_ms > 85) active_bars = 2;
    else if (ping_ms > 45) active_bars = 3;

    const ImU32 active_col = (active_bars >= 3)
        ? to_imu32(theme.green)
        : (active_bars == 2 ? IM_COL32(234, 179, 8, 255) : to_imu32(theme.red));
    const ImU32 inactive_col = to_imu32(theme.border);

    for (int i = 0; i < 4; ++i) {
        const float h = 4.0f + i * 3.0f;
        const float x = pos.x + i * 4.5f;
        const float y = pos.y + (13.0f - h);
        dl->AddRectFilled(
            ImVec2(x, y),
            ImVec2(x + 3.0f, pos.y + 13.0f),
            (i < active_bars) ? active_col : inactive_col,
            1.0f
        );
    }
}

void render_lobby_dashboard(
    LobbyState& state,
    const core::EmulatorRegistry& registry,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    const LobbyCallbacks& callbacks
) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);

    constexpr ImGuiWindowFlags root_flags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##LobbyDashboardRoot", nullptr, root_flags);
    ImGui::PopStyleVar(2);

    const float total_w = ImGui::GetContentRegionAvail().x;
    const float total_h = ImGui::GetContentRegionAvail().y;
    const float aspect = (total_h > 1.0f) ? (total_w / total_h) : 1.77f;
    // Preserve full 16:9 / 16:10 layout when wide; proportionally scale down for 4:3 (e.g. 1024x768, 800x600)
    const bool is_widescreen = (total_w >= 1340.0f) || (aspect >= 1.50f && total_w >= 1150.0f);
    const float ui_scale = is_widescreen ? 1.0f : std::clamp(total_w / 1280.0f, 0.62f, 1.0f);
    const float gap = std::round(10.0f * ui_scale);

    // Precompute roulette 4:3 card dimensions (6 cards on widescreen, 3-4 on narrow 4:3)
    const int kTargetCards = (total_w >= 1200.0f) ? 6 : (total_w >= 920.0f ? 4 : 3);
    const float icon_btn_w = std::round(84.0f * ui_scale);
    const float icon_btn_gap = std::round(14.0f * ui_scale);
    const float icons_row_w = 5.0f * icon_btn_w + 4.0f * icon_btn_gap;
    const float icons_block_w = icons_row_w + std::round(16.0f * ui_scale);
    const float host_col_w = std::round(156.0f * ui_scale);
    const float arrow_w = std::round(28.0f * ui_scale);
    const float avail_strip = std::max(140.0f, total_w - std::round(28.0f * ui_scale) - icons_block_w - host_col_w - arrow_w * 2.0f - std::round(20.0f * ui_scale));
    const float card_w = std::floor((avail_strip - (kTargetCards - 1) * 6.0f) / static_cast<float>(kTargetCards));
    const float thumb_w = std::max(40.0f, card_w - 8.0f);
    const float thumb_h = std::floor(thumb_w * 0.75f); // Exact 4:3 SNES aspect ratio
    const float row_h = thumb_h + std::round(56.0f * ui_scale); // Room for 2 lines of ROM title + descenders
    const bool show_top_carousel = (state.active_tab == MainTab::Lobby);
    const float top_bar_h = show_top_carousel
        ? std::max(std::round(204.0f * ui_scale), row_h + std::round(24.0f * ui_scale))
        : std::round(146.0f * ui_scale);

    // Scan SNES ROMs for the roulette
    struct RomCardItem {
        std::string title;
        std::string full_path;
        bool is_placeholder = false;
    };

    static int last_rom_scan_frame = -1000;
    static int last_rompack_rev = -1;
    static std::vector<std::string> cached_bsnes_roms;
    const int cur_frame = ImGui::GetFrameCount();
    if (last_rompack_rev != state.rompack_sync_rev) {
        registry.invalidate_rom_cache("bsnes");
    }
    if (cur_frame - last_rom_scan_frame > 30 || last_rompack_rev != state.rompack_sync_rev) {
        if (const auto* bsnes_cfg = registry.find_by_id("bsnes")) {
            cached_bsnes_roms = registry.scan_roms(*bsnes_cfg);
        } else {
            cached_bsnes_roms.clear();
        }
        last_rom_scan_frame = cur_frame;
        last_rompack_rev = state.rompack_sync_rev;
    }

    std::vector<RomCardItem> all_rom_items;
    for (const auto& p : cached_bsnes_roms) {
        all_rom_items.push_back({std::filesystem::path(p).filename().string(), p, false});
    }

    auto contains_ci = [](const std::string& haystack, const char* needle) -> bool {
        if (!needle || needle[0] == '\0') return true;
        std::string h = haystack;
        std::string n = needle;
        for (char& c : h) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return h.find(n) != std::string::npos;
    };

    std::vector<RomCardItem> rom_items;
    for (const auto& item : all_rom_items) {
        if (contains_ci(item.title, state.rom_search)) {
            rom_items.push_back(item);
        }
    }

    if (state.selected_rom_idx >= static_cast<int>(rom_items.size())) {
        state.selected_rom_idx = 0;
    }
    if (!rom_items.empty() && state.carousel_offset >= static_cast<int>(rom_items.size())) {
        state.carousel_offset = 0;
    }

    const int lang = state.profile.language_idx;
    const std::string sel_title = all_rom_items.empty()
        ? tr(lang, "No ROMs found", "Nenhuma ROM encontrada", "No se encontraron ROMs")
        : (rom_items.empty() ? tr(lang, "No matching ROM", "Nenhuma ROM encontrada", "Ninguna ROM coincide") : rom_items[state.selected_rom_idx].title);

    // =========================================================================
    // UNIFIED TOP BAR: 5 Icons (left) + 4:3 SNES Games Roulette (right)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.bar_bg);
    ImGui::BeginChild(
        "##TopIconBar",
        ImVec2(total_w, top_bar_h),
        true,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
    );
    {
        // Left block: bsnes logo + Rollback Netcode banner side-by-side above 4 icons, Search bar at bottom
        ImGui::SetCursorPos(ImVec2(std::round(14.0f * ui_scale), std::round(10.0f * ui_scale)));
        ImGui::BeginGroup();
        {
            if (atlas.brand_wordmark) {
                const float logo_top_y = ImGui::GetCursorPosY();
                const float wm_h = std::round(44.0f * ui_scale);
                const float wm_w = std::round(wm_h * (380.0f / 72.0f));
                ImGui::Image(
                    reinterpret_cast<ImTextureID>(atlas.brand_wordmark),
                    ImVec2(wm_w, wm_h)
                );
                ImGui::SetCursorPosY(logo_top_y + wm_h + std::round(4.0f * ui_scale));
            } else if (atlas.logo_bsnes && atlas.logo_bsnes_w > 0 && atlas.logo_bsnes_h > 0) {
                const float logo_top_y = ImGui::GetCursorPosY();
                const float bs_w = std::round(static_cast<float>(atlas.logo_bsnes_w) * ui_scale);
                const float bs_h = std::round(static_cast<float>(atlas.logo_bsnes_h) * ui_scale);
                ImGui::Image(
                    reinterpret_cast<ImTextureID>(atlas.logo_bsnes),
                    ImVec2(bs_w, bs_h)
                );
                if (atlas.logo_banner && atlas.logo_banner_w > 0 && atlas.logo_banner_h > 0) {
                    const float bn_w = std::round(static_cast<float>(atlas.logo_banner_w) * ui_scale);
                    const float bn_h = std::round(static_cast<float>(atlas.logo_banner_h) * ui_scale);
                    ImGui::SameLine(0.0f, std::round(8.0f * ui_scale));
                    const float banner_y = logo_top_y + std::max(0.0f, (bs_h - bn_h) * 0.5f);
                    ImGui::SetCursorPosY(banner_y);
                    ImGui::Image(
                        reinterpret_cast<ImTextureID>(atlas.logo_banner),
                        ImVec2(bn_w, bn_h)
                    );
                }
                ImGui::SetCursorPosY(logo_top_y + bs_h + std::round(4.0f * ui_scale));
            }
            if (icon_button("##btn_controller", atlas.icon_controller, tr(lang, "Controls", "Controles", "Controles"), tr(lang, "Controller / Input Config", "Configuração de Controles", "Configuración de Controles"), theme, state.active_modal == ModalType::ControllerConfig, ui_scale)) {
                if (callbacks.on_open_input_settings) {
                    callbacks.on_open_input_settings();
                } else {
                    state.active_modal = ModalType::ControllerConfig;
                }
            }
            ImGui::SameLine(0.0f, icon_btn_gap);
            if (icon_button("##btn_settings", atlas.icon_settings, tr(lang, "Settings", "Configurações", "Ajustes"), tr(lang, "Settings", "Configurações", "Ajustes"), theme, state.active_modal == ModalType::Settings, ui_scale)) {
                state.active_modal = ModalType::Settings;
            }
            ImGui::SameLine(0.0f, icon_btn_gap);
            if (icon_button("##btn_profile_icon", atlas.icon_player_settings, tr(lang, "Profile", "Perfil", "Perfil"), tr(lang, "Player Profile & Themes", "Perfil e Temas", "Perfil y Temas"), theme, state.active_modal == ModalType::PlayerProfile, ui_scale)) {
                state.active_modal = ModalType::PlayerProfile;
            }
            ImGui::SameLine(0.0f, icon_btn_gap);
            if (icon_button("##btn_roms_folder", atlas.icon_roms_folder, "ROMs", tr(lang, "Open ROMs Folder", "Abrir Pasta de ROMs", "Abrir Carpeta de ROMs"), theme, false, ui_scale)) {
                if (const auto* bsnes_cfg = registry.find_by_id("bsnes"); bsnes_cfg && !bsnes_cfg->roms_dir.empty()) {
                    std::error_code ec;
                    std::filesystem::path dir(bsnes_cfg->roms_dir);
                    std::filesystem::create_directories(dir, ec);
                    const std::string abs_dir = std::filesystem::absolute(dir, ec).string();
                    const std::string& target = abs_dir.empty() ? bsnes_cfg->roms_dir : abs_dir;
#ifdef _WIN32
                    ShellExecuteA(nullptr, "open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
                    std::string cmd = "xdg-open \"" + target + "\" >/dev/null 2>&1 &";
                    std::system(cmd.c_str());
#endif
                }
            }
            ImGui::SameLine(0.0f, icon_btn_gap);
            if (help_icon_button("##btn_guide", tr(lang, "Guide", "Guia", "Guía"), tr(lang, "Quick Guide & Shortcuts", "Guia Rápido e Atalhos", "Guía Rápida y Atajos"), theme, state.active_modal == ModalType::QuickGuide, ui_scale)) {
                state.active_modal = ModalType::QuickGuide;
            }

            if (show_top_carousel) {
                // Search icon + bar directly below the 4 icons
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 2.0f);
            const float fh = ImGui::GetFrameHeight();
            {
                ImDrawList* sdl = ImGui::GetWindowDrawList();
                const ImVec2 sp = ImGui::GetCursorScreenPos();
                const ImVec2 ssz(fh, fh);
                if (ImGui::InvisibleButton("##RomSearchToggle", ssz)) {
                    state.show_rom_search = !state.show_rom_search;
                    if (!state.show_rom_search) {
                        state.rom_search[0] = '\0';
                        state.carousel_offset = 0;
                        state.selected_rom_idx = 0;
                    }
                }
                const bool shov = ImGui::IsItemHovered();
                const bool sact = state.show_rom_search || state.rom_search[0] != '\0';
                sdl->AddRectFilled(sp, ImVec2(sp.x + ssz.x, sp.y + ssz.y),
                    sact ? to_imu32(theme.sel_bg) : (shov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)), 8.0f);
                sdl->AddRect(sp, ImVec2(sp.x + ssz.x, sp.y + ssz.y),
                    (shov || sact) ? to_imu32(theme.accent) : to_imu32(theme.border), 8.0f);

                const ImU32 icon_col = (shov || sact) ? to_imu32(theme.accent) : to_imu32(theme.sub);
                const float r = fh * 0.19f;
                const ImVec2 cc(sp.x + fh * 0.43f, sp.y + fh * 0.43f);
                sdl->AddCircle(cc, r, icon_col, 20, 2.0f);
                sdl->AddLine(
                    ImVec2(cc.x + r * 0.72f, cc.y + r * 0.72f),
                    ImVec2(sp.x + fh * 0.76f, sp.y + fh * 0.76f),
                    icon_col,
                    2.2f
                );
                if (shov) ImGui::SetTooltip("%s", tr(lang, "Search ROMs", "Buscar ROMs", "Buscar ROMs"));
            }

            ImGui::SameLine(0.0f, 6.0f);
            const float search_w = (state.rom_search[0] != '\0')
                ? (icons_row_w - fh * 2.0f - 10.0f)
                : (icons_row_w - fh - 6.0f);
            ImGui::SetNextItemWidth(search_w);
            if (ImGui::InputTextWithHint("##RomSearchInput", tr(lang, "Search ROM...", "Buscar ROM...", "Buscar ROM..."), state.rom_search, sizeof(state.rom_search))) {
                state.carousel_offset = 0;
                state.selected_rom_idx = 0;
            }
            if (state.rom_search[0] != '\0') {
                ImGui::SameLine(0.0f, 4.0f);
                ImDrawList* xdl = ImGui::GetWindowDrawList();
                const ImVec2 xp0 = ImGui::GetCursorScreenPos();
                const ImVec2 xsz(fh, fh);
                if (ImGui::InvisibleButton("##ClearRomSearch", xsz)) {
                    state.rom_search[0] = '\0';
                    state.carousel_offset = 0;
                    state.selected_rom_idx = 0;
                }
                const bool xhov = ImGui::IsItemHovered();
                const bool xact = ImGui::IsItemActive();
                xdl->AddRectFilled(
                    xp0,
                    ImVec2(xp0.x + xsz.x, xp0.y + xsz.y),
                    xact ? to_imu32(theme.sel_bg) : (xhov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)),
                    8.0f
                );
                xdl->AddRect(
                    xp0,
                    ImVec2(xp0.x + xsz.x, xp0.y + xsz.y),
                    xhov ? to_imu32(theme.accent) : to_imu32(theme.border),
                    8.0f
                );
                const ImU32 xcol = xhov ? to_imu32(theme.accent) : to_imu32(theme.text);
                const float cx = xp0.x + fh * 0.5f;
                const float cy = xp0.y + fh * 0.5f;
                const float xr = fh * 0.19f;
                xdl->AddLine(ImVec2(cx - xr, cy - xr), ImVec2(cx + xr, cy + xr), xcol, 2.0f);
                xdl->AddLine(ImVec2(cx + xr, cy - xr), ImVec2(cx - xr, cy + xr), xcol, 2.0f);
            }

            // Selected game name & count right below the search bar
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3.0f);
            if (state.rom_search[0] != '\0') {
                ImGui::TextColored(theme.accent, "ROMS (%zu/%zu)", rom_items.size(), all_rom_items.size());
            } else {
                ImGui::TextColored(theme.accent, "ROMS (%zu)", all_rom_items.size());
            }
            ImGui::SameLine(0.0f, 6.0f);
            const std::string sel_stem = all_rom_items.empty() || rom_items.empty()
                ? sel_title
                : std::filesystem::path(sel_title).stem().string();
            ImGui::PushTextWrapPos(icons_block_w - 8.0f);
            ImGui::TextColored(theme.sub, "%s", sel_stem.c_str());
                ImGui::PopTextWrapPos();
            }
        }
        ImGui::EndGroup();

        if (show_top_carousel) {
        const float carousel_y = std::floor((top_bar_h - row_h) * 0.5f);
        ImGui::SetCursorPos(ImVec2(icons_block_w + 14.0f, carousel_y));
        ImGui::BeginGroup();
        {
            // Roulette row: < | 6x 4:3 cards with 2-line ROM title | > | Host Match button on the right
            const int visible_count = kTargetCards;

            if (rom_items.empty()) {
                if (all_rom_items.empty()) {
                    if (state.rompack_busy) {
                        ImGui::TextColored(theme.accent, "%s",
                            state.rompack_status.empty() ? "Syncing ROM pack..." : state.rompack_status.c_str());
                    } else {
                        ImGui::TextColored(theme.muted, "%s", tr(lang,
                            "No SNES ROMs found in the configured ROM folder.",
                            "Nenhuma ROM de SNES encontrada na pasta de ROMs.",
                            "No se encontraron ROMs de SNES en la carpeta de ROMs."));
                    }
                } else {
                    ImGui::TextColored(theme.muted, "No ROMs match '%s'.", state.rom_search);
                }
            } else {
                const int step = std::max(1, visible_count / 2);
                if (carousel_arrow_button("##RomPrev", ImVec2(arrow_w, row_h), true, atlas, theme)) {
                    state.carousel_offset = (state.carousel_offset - step + static_cast<int>(rom_items.size()))
                        % static_cast<int>(rom_items.size());
                }

                static constexpr std::array<ImU32, 6> kThumbTop = {
                    IM_COL32(2, 132, 199, 255),
                    IM_COL32(217, 119, 6, 255),
                    IM_COL32(126, 34, 206, 255),
                    IM_COL32(190, 18, 60, 255),
                    IM_COL32(5, 150, 105, 255),
                    IM_COL32(79, 70, 229, 255)
                };
                static constexpr std::array<ImU32, 6> kThumbBot = {
                    IM_COL32(30, 58, 138, 255),
                    IM_COL32(153, 27, 27, 255),
                    IM_COL32(15, 23, 42, 255),
                    IM_COL32(24, 24, 27, 255),
                    IM_COL32(17, 94, 89, 255),
                    IM_COL32(49, 46, 129, 255)
                };

                ImDrawList* dl = ImGui::GetWindowDrawList();
                const int count = std::min(visible_count, static_cast<int>(rom_items.size()));
                for (int slot = 0; slot < count; ++slot) {
                    const int idx = (state.carousel_offset + slot) % static_cast<int>(rom_items.size());
                    const auto& item = rom_items[idx];
                    const bool is_sel = (idx == state.selected_rom_idx);

                    ImGui::SameLine(0.0f, 6.0f);
                    ImGui::PushID(500 + idx);
                    const ImVec2 p0 = ImGui::GetCursorScreenPos();
                    if (ImGui::InvisibleButton("##RomCard", ImVec2(card_w, row_h))) {
                        state.selected_rom_idx = idx;
                    }
                    const bool hov = ImGui::IsItemHovered();
                    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        state.selected_rom_idx = idx;
                        state.launch_mode_rom_path = item.full_path;
                        state.launch_mode_game_name = item.title;
                        state.launch_mode_prompt_open = true;
                    }
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                        state.selected_rom_idx = idx;
                    }
                    if (ImGui::BeginPopupContextItem("rom_ctx")) {
                        if (ImGui::MenuItem(tr(lang, "Play Offline", "Jogar Offline", "Jugar Offline"))) {
                            if (callbacks.on_launch_rom_offline) {
                                callbacks.on_launch_rom_offline(item.full_path, item.title, false);
                            }
                        }
                        if (ImGui::MenuItem(tr(lang, "Start Speedrun", "Iniciar Speedrun", "Iniciar Speedrun"))) {
                            if (callbacks.on_launch_rom_offline) {
                                callbacks.on_launch_rom_offline(item.full_path, item.title, true);
                            }
                        }
                        if (state.is_hosting && state.hosted_game == item.title) {
                            if (ImGui::MenuItem(tr(lang, "Cancel Hosting", "Cancelar Sala", "Cancelar Sala"))) {
                                if (callbacks.on_cancel_host) callbacks.on_cancel_host();
                            }
                        } else {
                            if (ImGui::MenuItem(tr(lang, "Host Match (Wait)", "Criar Sala (Aguardar)", "Crear Sala (Esperar)"))) {
                                state.host_draft.game_name = item.title;
                                state.host_draft.rom_path = item.full_path;
                                state.host_draft.delay_frames = state.profile.default_delay;
                                state.active_modal = ModalType::HostMatch;
                            }
                        }
                        ImGui::EndPopup();
                    }

                    dl->AddRectFilled(
                        p0,
                        ImVec2(p0.x + card_w, p0.y + row_h),
                        is_sel ? to_imu32(theme.sel_bg) : (hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)),
                        6.0f
                    );
                    dl->AddRect(
                        p0,
                        ImVec2(p0.x + card_w, p0.y + row_h),
                        is_sel ? to_imu32(theme.accent) : to_imu32(theme.border),
                        6.0f,
                        0,
                        is_sel ? 2.0f : 1.0f
                    );

                    const ImVec2 th0(p0.x + 4.0f, p0.y + 4.0f);
                    const ImVec2 th1(th0.x + thumb_w, th0.y + thumb_h);
                    const std::string stem = std::filesystem::path(item.title).stem().string();
                    if (SDL_Texture* thumb_tex = atlas.thumbnail(stem)) {
                        dl->AddImage(reinterpret_cast<ImTextureID>(thumb_tex), th0, th1);
                    } else {
                        const int pal = idx % 6;
                        dl->AddRectFilledMultiColor(th0, th1, kThumbTop[pal], kThumbTop[pal], kThumbBot[pal], kThumbBot[pal]);
                        dl->AddText(ImVec2(th0.x + 6.0f, th0.y + 5.0f), IM_COL32(255, 255, 255, 230), "SNES");
                    }
                    dl->AddRect(th0, th1, to_imu32(theme.border), 3.0f);

                    // ROM name below thumbnail (up to 2 centered lines)
                    const float max_text_w = card_w - 8.0f;
                    std::string line1 = stem;
                    std::string line2;
                    if (ImGui::CalcTextSize(line1.c_str()).x > max_text_w) {
                        size_t split_at = line1.size();
                        while (split_at > 0 && ImGui::CalcTextSize(line1.substr(0, split_at).c_str()).x > max_text_w) {
                            --split_at;
                        }
                        const size_t space_pos = line1.rfind(' ', split_at);
                        if (space_pos != std::string::npos && space_pos > 0) {
                            split_at = space_pos;
                            line2 = line1.substr(split_at + 1);
                        } else {
                            line2 = line1.substr(split_at);
                        }
                        line1 = line1.substr(0, split_at);
                    }

                    dl->PushClipRect(
                        ImVec2(p0.x + 4.0f, th1.y + 2.0f),
                        ImVec2(p0.x + card_w - 4.0f, p0.y + row_h - 2.0f),
                        true
                    );
                    const ImU32 title_col = is_sel ? to_imu32(theme.green) : to_imu32(theme.text);
                    const float line_h = ImGui::GetTextLineHeight();
                    const float w1 = ImGui::CalcTextSize(line1.c_str()).x;
                    dl->AddText(
                        ImVec2(p0.x + std::max(4.0f, (card_w - w1) * 0.5f), th1.y + 3.0f),
                        title_col,
                        line1.c_str()
                    );
                    if (!line2.empty()) {
                        const float w2 = ImGui::CalcTextSize(line2.c_str()).x;
                        dl->AddText(
                            ImVec2(p0.x + std::max(4.0f, (card_w - w2) * 0.5f), th1.y + 3.0f + line_h),
                            title_col,
                            line2.c_str()
                        );
                    }
                    dl->PopClipRect();

                    if (hov) {
                        ImGui::SetTooltip(tr(lang,
                            "%s\nDouble-click: Play / Speedrun | Right-click: Options",
                            "%s\nClique duplo: Jogar / Speedrun | Botão direito: Opções",
                            "%s\nDoble clic: Jugar / Speedrun | Clic derecho: Opciones"), item.title.c_str());
                    }
                    ImGui::PopID();
                }

                ImGui::SameLine(0.0f, 6.0f);
                if (carousel_arrow_button("##RomNext", ImVec2(arrow_w, row_h), false, atlas, theme)) {
                    state.carousel_offset = (state.carousel_offset + step) % static_cast<int>(rom_items.size());
                }

                // Dedicated Host Match button on the right of the roulette (pixel-centered text)
                ImGui::SameLine(0.0f, std::round(10.0f * ui_scale));
                const float host_btn_h = std::round(44.0f * ui_scale);
                const float host_y = std::round(8.0f * ui_scale) + std::max(0.0f, (row_h - host_btn_h) * 0.42f);
                ImGui::SetCursorPosY(host_y);
                {
                    const ImVec2 hsz(std::max(72.0f, host_col_w - std::round(12.0f * ui_scale)), host_btn_h);
                    const ImVec2 hp0 = ImGui::GetCursorScreenPos();
                    const bool disabled = (!state.is_hosting && rom_items.empty());
                    if (disabled) ImGui::BeginDisabled();
                    const bool hclick = ImGui::InvisibleButton("##HostMatchBtn", hsz);
                    const bool hhov = ImGui::IsItemHovered();
                    const bool hact = ImGui::IsItemActive();
                    if (disabled) ImGui::EndDisabled();

                    ImU32 hbg = state.is_hosting
                        ? (hact ? IM_COL32(209, 46, 46, 255) : (hhov ? IM_COL32(245, 96, 96, 255) : to_imu32(theme.red)))
                        : (hact ? IM_COL32(28, 173, 82, 255) : (hhov ? IM_COL32(61, 219, 117, 255) : to_imu32(theme.green)));
                    if (disabled) hbg = to_imu32(theme.card_bg);

                    dl->AddRectFilled(hp0, ImVec2(hp0.x + hsz.x, hp0.y + hsz.y), hbg, 8.0f);
                    const char* hlabel = state.is_hosting
                        ? tr(lang, "Cancel Host", "Cancelar Sala", "Cancelar Sala")
                        : tr(lang, "Host Match", "Criar Sala", "Crear Sala");
                    const ImVec2 hts = ImGui::CalcTextSize(hlabel);
                    const ImU32 htxt = state.is_hosting
                        ? IM_COL32(255, 255, 255, 255)
                        : (disabled ? to_imu32(theme.muted) : IM_COL32(10, 20, 14, 255));
                    dl->AddText(
                        ImVec2(hp0.x + (hsz.x - hts.x) * 0.5f, hp0.y + (hsz.y - hts.y) * 0.5f - 2.5f),
                        htxt,
                        hlabel
                    );

                    if (hclick) {
                        if (state.is_hosting) {
                            if (callbacks.on_cancel_host) callbacks.on_cancel_host();
                        } else if (!rom_items.empty()) {
                            state.host_draft.game_name = sel_title;
                            state.host_draft.rom_path = rom_items[state.selected_rom_idx].full_path;
                            state.host_draft.delay_frames = state.profile.default_delay;
                            state.active_modal = ModalType::HostMatch;
                        }
                    }

                    // Manual Sync ROMs button hidden: ROM pack syncs automatically on startup.
                }

                if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
                    const float wheel = ImGui::GetIO().MouseWheel;
                    if (wheel > 0.0f) {
                        state.carousel_offset = (state.carousel_offset - 1 + static_cast<int>(rom_items.size()))
                            % static_cast<int>(rom_items.size());
                    } else if (wheel < 0.0f) {
                        state.carousel_offset = (state.carousel_offset + 1) % static_cast<int>(rom_items.size());
                    }
                }
            }
        }
        ImGui::EndGroup();
        }

        // Sync ROMs button hidden: only show a passive status badge while syncing automatically
        if (!show_top_carousel && state.rompack_configured && state.rompack_busy) {
            const float lang_w = std::round(58.0f * ui_scale);
            const float sync_h = std::round(26.0f * ui_scale);
            const char* slbl = tr(lang, "Syncing ROMs...", "Sincronizando ROMs...", "Sincronizando ROMs...");
            const ImVec2 sts = ImGui::CalcTextSize(slbl);
            const float sync_w = sts.x + std::round(22.0f * ui_scale);
            ImGui::SetCursorPos(ImVec2(total_w - lang_w - sync_w - std::round(18.0f * ui_scale), std::round(8.0f * ui_scale)));
            ImDrawList* sdl = ImGui::GetWindowDrawList();
            const ImVec2 sp0 = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(sync_w, sync_h));
            const bool shov = ImGui::IsItemHovered();
            sdl->AddRectFilled(sp0, ImVec2(sp0.x + sync_w, sp0.y + sync_h),
                to_imu32(theme.card_bg), 6.0f * ui_scale);
            sdl->AddRect(sp0, ImVec2(sp0.x + sync_w, sp0.y + sync_h),
                to_imu32(theme.border), 6.0f * ui_scale);
            sdl->AddText(
                ImVec2(sp0.x + (sync_w - sts.x) * 0.5f, sp0.y + (sync_h - sts.y) * 0.5f - 1.0f),
                to_imu32(theme.accent),
                slbl
            );
            if (shov && !state.rompack_status.empty()) {
                ImGui::SetTooltip("%s", state.rompack_status.c_str());
            }
        }

        // Decorative SNES games banner filling the entire right header area smoothly
        if (!show_top_carousel && atlas.snes_banner) {
            const float bx0 = icons_block_w + std::round(6.0f * ui_scale);
            const float bx1 = total_w - std::round(4.0f * ui_scale);
            const float bw = bx1 - bx0;
            if (bw > std::round(120.0f * ui_scale)) {
                const float bh = top_bar_h - std::round(4.0f * ui_scale);
                const float by0 = std::round(2.0f * ui_scale);
                ImDrawList* bdl = ImGui::GetWindowDrawList();
                const ImVec2 win_p = ImGui::GetWindowPos();
                const ImVec2 p0(win_p.x + bx0, win_p.y + by0);
                const ImVec2 p1(win_p.x + bx1, win_p.y + by0 + bh);
                bdl->AddImageRounded(
                    reinterpret_cast<ImTextureID>(atlas.snes_banner),
                    p0, p1, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                    IM_COL32(255, 255, 255, 225), 6.0f * ui_scale
                );
                // Smooth left & subtle right edge fade blending into dark header
                const float fade_w = std::min(bw * 0.22f, std::round(104.0f * ui_scale));
                const ImU32 bar_col_solid = to_imu32(theme.bar_bg);
                const ImU32 bar_col_clear = (bar_col_solid & 0x00FFFFFFu);
                bdl->AddRectFilledMultiColor(p0, ImVec2(p0.x + fade_w, p1.y),
                    bar_col_solid, bar_col_clear, bar_col_clear, bar_col_solid);
                const float rf_w = std::round(64.0f * ui_scale);
                bdl->AddRectFilledMultiColor(ImVec2(p1.x - rf_w, p0.y), p1,
                    bar_col_clear, IM_COL32(14, 17, 22, 165), IM_COL32(14, 17, 22, 165), bar_col_clear);

                // Crisp brand credit centered in the open dark space between ROMs and the SNES controller
                const float text_x0 = p0.x + std::round(18.0f * ui_scale);
                const float avail_mid_w = (p1.x - std::round(340.0f * ui_scale)) - text_x0;
                if (avail_mid_w > std::round(150.0f * ui_scale)) {
                    const char* line1 = "ROLLBACK NETCODE";
                    const char* line2 = "BY LIPEROCK OFICIAL";
                    const float base_fs = ImGui::GetFontSize();
                    const float fs1 = std::round(base_fs * 0.96f);
                    const float fs2 = std::round(base_fs * 1.18f);
                    ImFont* fnt = ImGui::GetFont();
                    const ImVec2 ts1 = fnt->CalcTextSizeA(fs1, FLT_MAX, 0.0f, line1);
                    const ImVec2 ts2 = fnt->CalcTextSizeA(fs2, FLT_MAX, 0.0f, line2);
                    const float block_h = ts1.y + std::round(6.0f * ui_scale) + ts2.y;
                    const float mid_x = text_x0 + avail_mid_w * 0.44f;
                    const float start_y = p0.y + (bh - block_h) * 0.5f;
                    // Subtle dark shadow for instant readability
                    bdl->AddText(fnt, fs1, ImVec2(mid_x - ts1.x * 0.5f + 1.0f, start_y + 1.0f),
                        IM_COL32(0, 0, 0, 190), line1);
                    bdl->AddText(fnt, fs1, ImVec2(mid_x - ts1.x * 0.5f, start_y),
                        to_imu32(theme.accent), line1);
                    bdl->AddText(fnt, fs2, ImVec2(mid_x - ts2.x * 0.5f + 1.0f, start_y + ts1.y + std::round(6.0f * ui_scale) + 1.0f),
                        IM_COL32(0, 0, 0, 210), line2);
                    bdl->AddText(fnt, fs2, ImVec2(mid_x - ts2.x * 0.5f, start_y + ts1.y + std::round(6.0f * ui_scale)),
                        IM_COL32(238, 244, 255, 245), line2);
                }
            }
        }

        // Top-right translation / language icon button (EN / PT / ES)
        {
            const float lang_w = std::round(58.0f * ui_scale);
            const float lang_h = std::round(26.0f * ui_scale);
            ImGui::SetCursorPos(ImVec2(total_w - lang_w - std::round(10.0f * ui_scale), std::round(8.0f * ui_scale)));
            ImDrawList* ldl = ImGui::GetWindowDrawList();
            const ImVec2 lp0 = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##LangToggleBtn", ImVec2(lang_w, lang_h))) {
                ImGui::OpenPopup("##LangSelectPopup");
            }
            const bool lhov = ImGui::IsItemHovered();
            ldl->AddRectFilled(lp0, ImVec2(lp0.x + lang_w, lp0.y + lang_h),
                lhov ? to_imu32(theme.hover_bg) : IM_COL32(16, 20, 27, 232), 6.0f * ui_scale);
            ldl->AddRect(lp0, ImVec2(lp0.x + lang_w, lp0.y + lang_h),
                lhov ? to_imu32(theme.accent) : to_imu32(theme.border), 6.0f * ui_scale);

            // Procedural globe icon on the left
            const float gr = 6.5f * ui_scale;
            const ImVec2 gc(lp0.x + std::round(14.0f * ui_scale), lp0.y + lang_h * 0.5f);
            const ImU32 gcol = lhov ? to_imu32(theme.accent) : to_imu32(theme.sub);
            ldl->AddCircle(gc, gr, gcol, 20, 1.4f);
            ldl->AddLine(ImVec2(gc.x - gr, gc.y), ImVec2(gc.x + gr, gc.y), gcol, 1.1f);
            ldl->AddLine(ImVec2(gc.x, gc.y - gr), ImVec2(gc.x, gc.y + gr), gcol, 1.1f);
            ldl->AddBezierQuadratic(ImVec2(gc.x, gc.y - gr), ImVec2(gc.x - gr * 0.65f, gc.y), ImVec2(gc.x, gc.y + gr), gcol, 1.1f, 10);
            ldl->AddBezierQuadratic(ImVec2(gc.x, gc.y - gr), ImVec2(gc.x + gr * 0.65f, gc.y), ImVec2(gc.x, gc.y + gr), gcol, 1.1f, 10);

            const char* code = lang_short_code(lang);
            const ImVec2 cts = ImGui::CalcTextSize(code);
            const float code_x0 = lp0.x + std::round(24.0f * ui_scale);
            ldl->AddText(ImVec2(code_x0 + (lp0.x + lang_w - code_x0 - cts.x) * 0.5f, lp0.y + (lang_h - cts.y) * 0.5f - 1.0f),
                lhov ? to_imu32(theme.text) : to_imu32(theme.sub), code);

            if (lhov) {
                ImGui::SetTooltip("%s", tr(lang, "Language (EN / PT / ES)", "Idioma (EN / PT / ES)", "Idioma (EN / PT / ES)"));
            }

            if (ImGui::BeginPopup("##LangSelectPopup")) {
                auto lang_item = [&](const char* label, int idx) {
                    const bool selected = (state.profile.language_idx == idx);
                    if (ImGui::MenuItem(label, nullptr, selected)) {
                        state.profile.language_idx = idx;
                        if (callbacks.on_language_changed) callbacks.on_language_changed(idx);
                    }
                };
                lang_item("English (EN)", 0);
                lang_item("Português (PT)", 2);
                lang_item("Español (ES)", 1);
                ImGui::EndPopup();
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Dummy(ImVec2(0.0f, 2.0f));

    // Compact view switcher bar (Lobby | Speedrun)
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        const float tab_h = std::max(24.0f, std::round(28.0f * ui_scale));
        const float tab_gap = std::round(5.0f * ui_scale);

        auto draw_tab_pill = [&](const char* id, const char* label, MainTab tab) {
            const bool active = (state.active_tab == tab);
            const ImVec2 ts = ImGui::CalcTextSize(label);
            const float tab_w = std::max(std::round(64.0f * ui_scale), ts.x + std::round(20.0f * ui_scale));
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton(id, ImVec2(tab_w, tab_h))) {
                state.active_tab = tab;
            }
            const bool hov = ImGui::IsItemHovered();
            tdl->AddRectFilled(
                p0,
                ImVec2(p0.x + tab_w, p0.y + tab_h),
                active ? to_imu32(theme.sel_bg) : (hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)),
                6.0f * ui_scale
            );
            tdl->AddRect(
                p0,
                ImVec2(p0.x + tab_w, p0.y + tab_h),
                (active || hov) ? to_imu32(theme.accent) : to_imu32(theme.border),
                6.0f * ui_scale,
                0,
                active ? 1.8f : 1.0f
            );
            tdl->AddText(
                ImVec2(p0.x + (tab_w - ts.x) * 0.5f, p0.y + (tab_h - ts.y) * 0.5f - 1.0f),
                active ? to_imu32(theme.accent) : (hov ? to_imu32(theme.text) : to_imu32(theme.sub)),
                label
            );
        };

        if (state.active_tab == MainTab::Lobby) {
            state.active_tab = MainTab::Channels;
        }
        draw_tab_pill("##MainTabChannels", tr(lang, "Games", "Jogos", "Juegos"), MainTab::Channels);
        ImGui::SameLine(0.0f, tab_gap);
        char sr_label[64];
        if (!state.speedruns.empty()) {
            std::snprintf(sr_label, sizeof(sr_label), "%s (%zu)", tr(lang, "Speedrun", "Speedrun", "Speedrun"), state.speedruns.size());
        } else {
            std::snprintf(sr_label, sizeof(sr_label), "%s", tr(lang, "Speedrun", "Speedrun", "Speedrun"));
        }
        draw_tab_pill("##MainTabSpeedrun", sr_label, MainTab::Speedrun);
        ImGui::SameLine(0.0f, tab_gap);
        char koth_label[64];
        if (!state.koth_rooms.empty()) {
            std::snprintf(koth_label, sizeof(koth_label), "KOTH / Crew (%zu)", state.koth_rooms.size());
        } else {
            std::snprintf(koth_label, sizeof(koth_label), "KOTH / Crew");
        }
        draw_tab_pill("##MainTabKoth", koth_label, MainTab::Koth);
        ImGui::SameLine(0.0f, tab_gap);
        char tn_label[64];
        if (!state.tournaments.empty()) {
            std::snprintf(tn_label, sizeof(tn_label), "%s (%zu)",
                tr(lang, "Tourneys", "Torneios", "Torneos"), state.tournaments.size());
        } else {
            std::snprintf(tn_label, sizeof(tn_label), "%s",
                tr(lang, "Tourneys", "Torneios", "Torneos"));
        }
        draw_tab_pill("##MainTabTournaments", tn_label, MainTab::Tournaments);
        ImGui::SameLine(0.0f, tab_gap);
        auto is_translated_rom_path = [](const std::string& full_path) -> bool {
            std::string lp = full_path;
            for (char& c : lp) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            static constexpr const char* kFolderHints[] = {
                "\\traduzidas\\", "/traduzidas/",
                "\\translated\\", "/translated/",
                "\\pt-br\\", "/pt-br/",
                "\\ptbr\\", "/ptbr/",
                "\\traducao\\", "/traducao/",
                "\\tradução\\", "/tradução/"
            };
            for (const char* hint : kFolderHints) {
                if (lp.find(hint) != std::string::npos) return true;
            }
            std::string fn = std::filesystem::path(full_path).filename().string();
            for (char& c : fn) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            static constexpr const char* kTags[] = {
                "(pt-br)", "[pt-br]", "(ptbr)", "[ptbr]",
                "(br)", "[br]", "(pt)", "[pt]",
                "[t+por", "[t-por", "(traduzido)", "[traduzido]",
                "(traducao)", "[traducao]", "(tradução)", "[tradução]",
                "(es)", "[es]", "[t+spa", "[t-spa"
            };
            for (const char* tag : kTags) {
                if (fn.find(tag) != std::string::npos) return true;
            }
            return false;
        };
        size_t translated_count = 0;
        for (const auto& r : all_rom_items) {
            if (is_translated_rom_path(r.full_path)) ++translated_count;
        }
        char tr_label[64];
        if (translated_count > 0) {
            std::snprintf(tr_label, sizeof(tr_label), "%s (%zu)",
                tr(lang, "Translated", "Traduzidas", "Traducidas"), translated_count);
        } else {
            std::snprintf(tr_label, sizeof(tr_label), "%s",
                tr(lang, "Translated", "Traduzidas", "Traducidas"));
        }
        draw_tab_pill("##MainTabTranslated", tr_label, MainTab::Translated);
        ImGui::SameLine(0.0f, tab_gap);
        int total_dm_unread = 0;
        for (const auto& kv : state.dm_threads) {
            total_dm_unread += kv.second.unread_count;
        }
        char fr_label[64];
        if (total_dm_unread > 0) {
            std::snprintf(fr_label, sizeof(fr_label), "%s (%d)",
                tr(lang, "Friends", "Amigos", "Amigos"), total_dm_unread);
        } else {
            std::snprintf(fr_label, sizeof(fr_label), "%s",
                tr(lang, "Friends", "Amigos", "Amigos"));
        }
        draw_tab_pill("##MainTabFriends", fr_label, MainTab::Friends);
        ImGui::SameLine(0.0f, tab_gap);
        draw_tab_pill("##MainTabRankings", tr(lang, "Rankings", "Rankings", "Rankings"), MainTab::Rankings);

        if (state.speedrun_timer.running) {
            ImGui::SameLine(0.0f, std::round(10.0f * ui_scale));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(4.0f * ui_scale));
            ImGui::TextColored(theme.green, "%s", tr(lang,
                "SR timer...",
                "SR ativo...",
                "SR activo..."));
        }
        // Global Online Chat + Replays + Voice + Online counter ALWAYS visible right-aligned across ALL tabs
        {
            char on_buf[48];
            std::snprintf(on_buf, sizeof(on_buf), "%s: %zu",
                tr(lang, "Online", "Online", "En línea"),
                state.players.size());
            const char* gchat_lbl = tr(lang, "Global Chat", "Chat Geral", "Chat Global");
            const char* rep_lbl = tr(lang, "Replays", "Replays", "Replays");
            const char* voz_lbl = state.voice.active
                ? tr(lang, "Voice On", "Voz On", "Voz On")
                : tr(lang, "Voice", "Voz", "Voz");
            const float oh = ImGui::GetTextLineHeight() + std::round(8.0f * ui_scale);
            const float ow = ImGui::CalcTextSize(on_buf).x + std::round(24.0f * ui_scale);
            const float gcw = ImGui::CalcTextSize(gchat_lbl).x + std::round(20.0f * ui_scale);
            const float repw = ImGui::CalcTextSize(rep_lbl).x + std::round(20.0f * ui_scale);
            const float vozw = ImGui::CalcTextSize(voz_lbl).x + std::round(20.0f * ui_scale);
            const float ggap = std::round(6.0f * ui_scale);
            const float right_x = total_w - ow;
            const float gc_x = right_x - ggap - gcw;
            const float rep_x = gc_x - ggap - repw;
            const float voz_x = rep_x - ggap - vozw;
            const float cur_end = 0.0f;
            if (voz_x > cur_end + 12.0f) {
                ImGui::SameLine(voz_x);
                const ImVec2 vp0 = ImGui::GetCursorScreenPos();
                const bool voz_click = ImGui::InvisibleButton("##VoiceToggleBtn", ImVec2(vozw, oh));
                const bool voz_hov = ImGui::IsItemHovered();
                ImDrawList* vdl = ImGui::GetWindowDrawList();
                vdl->AddRectFilled(vp0, ImVec2(vp0.x + vozw, vp0.y + oh),
                    state.voice.active
                        ? IM_COL32(28, 72, 46, 255)
                        : (voz_hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)),
                    6.0f * ui_scale);
                vdl->AddRect(vp0, ImVec2(vp0.x + vozw, vp0.y + oh),
                    (state.voice.active || voz_hov) ? to_imu32(theme.green) : to_imu32(theme.border),
                    6.0f * ui_scale);
                const ImVec2 vts = ImGui::CalcTextSize(voz_lbl);
                vdl->AddText(ImVec2(vp0.x + (vozw - vts.x) * 0.5f, vp0.y + (oh - vts.y) * 0.5f),
                    state.voice.active ? to_imu32(theme.green) : (voz_hov ? to_imu32(theme.accent) : to_imu32(theme.text)),
                    voz_lbl);
                if (voz_hov) {
                    ImGui::SetTooltip("%s", tr(lang,
                        "Join/leave voice chat (global or current room) and test mic",
                        "Entrar/sair do chat de voz (geral ou sala atual) e testar o microfone",
                        "Entrar/salir del chat de voz (global o sala actual) y probar el micrófono"));
                }
                if (voz_click && callbacks.on_voice_join_toggle) {
                    callbacks.on_voice_join_toggle();
                }
            }
            if (rep_x > cur_end + 12.0f) {
                ImGui::SameLine(rep_x);
                const ImVec2 rp0 = ImGui::GetCursorScreenPos();
                const bool rep_click = ImGui::InvisibleButton("##ReplaysBtn", ImVec2(repw, oh));
                const bool rep_hov = ImGui::IsItemHovered();
                ImDrawList* rdl = ImGui::GetWindowDrawList();
                rdl->AddRectFilled(rp0, ImVec2(rp0.x + repw, rp0.y + oh),
                    rep_hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg), 6.0f * ui_scale);
                rdl->AddRect(rp0, ImVec2(rp0.x + repw, rp0.y + oh),
                    rep_hov ? to_imu32(theme.accent) : to_imu32(theme.border), 6.0f * ui_scale);
                const ImVec2 rts = ImGui::CalcTextSize(rep_lbl);
                rdl->AddText(ImVec2(rp0.x + (repw - rts.x) * 0.5f, rp0.y + (oh - rts.y) * 0.5f),
                    rep_hov ? to_imu32(theme.accent) : to_imu32(theme.text), rep_lbl);
                if (rep_click) {
                    state.active_modal = ModalType::ReplaysBrowser;
                }
            }
            if (gc_x > cur_end + 12.0f) {
                ImGui::SameLine(gc_x);
                const ImVec2 gp0 = ImGui::GetCursorScreenPos();
                const bool gc_click = ImGui::InvisibleButton("##GlobalChatBtn", ImVec2(gcw, oh));
                const bool gc_hov = ImGui::IsItemHovered();
                ImDrawList* gdl = ImGui::GetWindowDrawList();
                gdl->AddRectFilled(gp0, ImVec2(gp0.x + gcw, gp0.y + oh),
                    gc_hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg), 6.0f * ui_scale);
                gdl->AddRect(gp0, ImVec2(gp0.x + gcw, gp0.y + oh),
                    gc_hov ? to_imu32(theme.accent) : to_imu32(theme.border), 6.0f * ui_scale);
                const ImVec2 gts = ImGui::CalcTextSize(gchat_lbl);
                gdl->AddText(ImVec2(gp0.x + (gcw - gts.x) * 0.5f, gp0.y + (oh - gts.y) * 0.5f),
                    gc_hov ? to_imu32(theme.accent) : to_imu32(theme.text), gchat_lbl);
                if (gc_hov) {
                    ImGui::SetTooltip("%s", tr(lang,
                        "Open global chat with all online players",
                        "Abrir chat geral com todos os jogadores online",
                        "Abrir chat global con todos los jugadores en línea"));
                }
                if (gc_click) {
                    ImGui::OpenPopup("##GlobalChatPopup");
                }
            }
            if (ImGui::BeginPopup("##GlobalChatPopup")) {
                const float pop_w = std::round(440.0f * ui_scale);
                const float pop_h = std::round(340.0f * ui_scale);
                ImGui::TextColored(theme.accent, "%s (%zu)",
                    tr(lang, "GLOBAL ONLINE CHAT", "CHAT GERAL ONLINE", "CHAT GLOBAL EN LÍNEA"),
                    state.players.size());
                ImGui::Separator();
                ImGui::BeginChild("##GlobalChatLog", ImVec2(pop_w, pop_h - 68.0f), true);
                for (const auto& msg : state.chat_messages) {
                    ImGui::TextColored(theme.muted, "[%s]", msg.timestamp.c_str());
                    ImGui::SameLine();
                    if (msg.is_system) {
                        ImGui::TextColored(theme.accent, "%s:", msg.sender.c_str());
                    } else {
                        ImGui::TextColored(theme.green, "%s:", msg.sender.c_str());
                    }
                    ImGui::SameLine();
                    ImGui::TextWrapped("%s", msg.text.c_str());
                }
                if (state.scroll_chat_to_bottom) {
                    ImGui::SetScrollHereY(1.0f);
                    state.scroll_chat_to_bottom = false;
                }
                ImGui::EndChild();

                const float send_w = std::round(76.0f * ui_scale);
                ImGui::SetNextItemWidth(pop_w - send_w - 8.0f);
                const bool g_enter = ImGui::InputTextWithHint(
                    "##GlobalChatInput",
                    tr(lang, "Message everyone online...", "Mensagem para todos online...", "Mensaje para todos en línea..."),
                    state.chat_input,
                    sizeof(state.chat_input),
                    ImGuiInputTextFlags_EnterReturnsTrue
                );
                if (g_enter) ImGui::SetKeyboardFocusHere(-1);
                ImGui::SameLine();
                const bool g_send = ImGui::Button(tr(lang, "Send##GChatSend", "Enviar##GChatSend", "Enviar##GChatSend"), ImVec2(send_w, 0.0f));
                if ((g_enter || g_send) && state.chat_input[0] != '\0') {
                    if (callbacks.on_send_chat) callbacks.on_send_chat(state.chat_input);
                    state.chat_input[0] = '\0';
                    state.scroll_chat_to_bottom = true;
                }
                ImGui::EndPopup();
            }

            if (right_x > cur_end + 12.0f) {
                ImGui::SameLine(right_x);
                const ImVec2 op0 = ImGui::GetCursorScreenPos();
                const bool on_click = ImGui::InvisibleButton("##OnlineCountBtn", ImVec2(ow, oh));
                const bool on_hov = ImGui::IsItemHovered();
                ImDrawList* odl = ImGui::GetWindowDrawList();
                odl->AddRectFilled(op0, ImVec2(op0.x + ow, op0.y + oh),
                    on_hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg), 6.0f * ui_scale);
                odl->AddRect(op0, ImVec2(op0.x + ow, op0.y + oh),
                    on_hov ? to_imu32(theme.accent) : to_imu32(theme.border), 6.0f * ui_scale);
                odl->AddCircleFilled(ImVec2(op0.x + 10.0f * ui_scale, op0.y + oh * 0.5f), 3.5f * ui_scale,
                    state.connected ? to_imu32(theme.green) : to_imu32(theme.muted));
                odl->AddText(ImVec2(op0.x + 18.0f * ui_scale, op0.y + (oh - ImGui::GetTextLineHeight()) * 0.5f),
                    state.connected ? to_imu32(theme.green) : to_imu32(theme.muted), on_buf);
                if (on_hov) {
                    ImGui::SetTooltip("%s", tr(lang,
                        "Click to see who is online",
                        "Clique para ver quem está online",
                        "Haz clic para ver quién está en línea"));
                }
                if (on_click) {
                    ImGui::OpenPopup("##OnlinePlayersPopup");
                }
            }
            if (ImGui::BeginPopup("##OnlinePlayersPopup")) {
                ImGui::TextColored(theme.accent, tr(lang,
                    "ONLINE PLAYERS (%zu)",
                    "JOGADORES ONLINE (%zu)",
                    "JUGADORES EN LÍNEA (%zu)"), state.players.size());
                ImGui::Separator();
                ImGui::Spacing();
                if (state.players.empty()) {
                    ImGui::TextColored(theme.muted, "%s", tr(lang, "No players online.", "Nenhum jogador online.", "No hay jugadores en línea."));
                } else {
                    for (const auto& op : state.players) {
                        ImGui::PushID(op.id.c_str());
                        const ImVec4 st_col = (op.status == PlayerStatus::Available)
                            ? theme.green
                            : ((op.status == PlayerStatus::Playing) ? theme.accent : theme.sub);
                        const char* st_lbl = (op.status == PlayerStatus::Available)
                            ? tr(lang, "Available", "Disponível", "Disponible")
                            : ((op.status == PlayerStatus::Playing)
                                ? tr(lang, "Playing", "Jogando", "Jugando")
                                : tr(lang, "Away", "Indisponível", "Ausente"));
                        const std::string room_lbl = op.channel.empty()
                            ? std::string(tr(lang, "Browsing games", "Na tela de Jogos", "Explorando juegos"))
                            : op.channel;

                        std::string row_txt = op.name + (op.is_self ? tr(lang, " (YOU)", " (VOCÊ)", " (TÚ)") : "")
                            + "  -  " + room_lbl;
                        if (op.ping_ms > 0 && !op.is_self) {
                            row_txt += "  (" + std::to_string(op.ping_ms) + " ms)";
                        }
                        ImGui::PushStyleColor(ImGuiCol_Text, op.is_self ? theme.accent : theme.text);
                        const bool row_click = ImGui::Selectable(row_txt.c_str(), false, 0, ImVec2(320.0f * ui_scale, 0.0f));
                        ImGui::PopStyleColor();
                        ImGui::SameLine();
                        ImGui::TextColored(st_col, "[%s]", st_lbl);

                        if (!op.is_self && op.status == PlayerStatus::Available) {
                            ImGui::SameLine();
                            ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
                            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
                            if (ImGui::SmallButton(tr(lang, "Challenge##OnChal", "Desafiar##OnChal", "Desafiar##OnChal"))) {
                                state.challenge_draft.target_player_id = op.id;
                                state.challenge_draft.target_player_name = op.name;
                                state.challenge_draft.mode_idx = 0;
                                if (!op.channel.empty()) {
                                    std::string op_lc = op.channel;
                                    for (char& c : op_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                    for (const auto& r : all_rom_items) {
                                        std::string rstem = std::filesystem::path(r.title).stem().string();
                                        std::string r_lc = rstem;
                                        for (char& c : r_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                        if (r_lc == op_lc) {
                                            state.challenge_draft.game_name = r.title;
                                            state.challenge_draft.rom_path = r.full_path;
                                            break;
                                        }
                                    }
                                }
                                state.active_modal = ModalType::ChallengePlayer;
                                ImGui::CloseCurrentPopup();
                            }
                            ImGui::PopStyleColor(2);
                        }

                        if (row_click && !op.channel.empty()) {
                            std::string op_lc = op.channel;
                            for (char& c : op_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                            for (const auto& r : all_rom_items) {
                                std::string rstem = std::filesystem::path(r.title).stem().string();
                                std::string r_lc = rstem;
                                for (char& c : r_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                if (r_lc == op_lc) {
                                    bool exists = false;
                                    for (const auto& jc : state.joined_channels) {
                                        std::string jlc = jc.stem;
                                        for (char& c : jlc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                        if (jlc == r_lc) { exists = true; break; }
                                    }
                                    if (!exists) {
                                        state.joined_channels.push_back({r.title, r.full_path, rstem});
                                    }
                                    state.active_tab = MainTab::Channels;
                                    state.channel_lobby_game = r.title;
                                    state.channel_lobby_rom_path = r.full_path;
                                    state.channel_lobby_open = true;
                                    state.scroll_channel_chat = true;
                                    if (callbacks.on_channel_changed) callbacks.on_channel_changed(rstem);
                                    break;
                                }
                            }
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndPopup();
            }
        }
    }

    ImGui::Dummy(ImVec2(0.0f, 2.0f));

    // Compact Voice Chat strip (shown while in a match or spectating)
    if (state.voice.active) {
        const float bar_h = std::round(38.0f * ui_scale);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
        ImGui::PushStyleColor(ImGuiCol_Border, state.voice.transmitting ? theme.green : theme.border);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f * ui_scale);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(10.0f * ui_scale), std::round(4.0f * ui_scale)));
        ImGui::BeginChild("##VoiceStrip", ImVec2(total_w, bar_h), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const float inner_h = ImGui::GetContentRegionAvail().y;
        const float text_y = ImGui::GetCursorPosY() + std::max(0.0f, std::round((inner_h - ImGui::GetTextLineHeight()) * 0.5f));
        ImGui::SetCursorPosY(text_y);
        const ImVec4 dot_col = state.voice.deafened
            ? theme.red
            : (state.voice.transmitting ? theme.green : theme.accent);
        ImGui::TextColored(dot_col, "%s", tr(lang, "VOICE:", "VOZ:", "VOZ:"));
        ImGui::SameLine();
        ImGui::SetCursorPosY(text_y);
        ImGui::TextColored(theme.text, "%s", state.voice.room_label.c_str());
        ImGui::SameLine();
        ImGui::SetCursorPosY(text_y);
        ImGui::TextColored(theme.muted, "(%d)", state.voice.peer_count + 1);

        // Live mic level meter so users can test their mic even alone
        {
            ImGui::SameLine();
            const float mw = std::round(64.0f * ui_scale);
            const float mh = std::round(8.0f * ui_scale);
            const ImVec2 mp = ImGui::GetCursorScreenPos();
            const float my = mp.y + std::round((ImGui::GetTextLineHeight() - mh) * 0.5f);
            ImDrawList* mdl = ImGui::GetWindowDrawList();
            mdl->AddRectFilled(ImVec2(mp.x, my), ImVec2(mp.x + mw, my + mh), IM_COL32(24, 28, 34, 255), 3.0f * ui_scale);
            const float fill = std::clamp(state.voice.mic_level, 0.0f, 1.0f);
            if (fill > 0.02f) {
                const ImU32 mcol = state.voice.transmitting ? to_imu32(theme.green) : to_imu32(theme.accent);
                mdl->AddRectFilled(ImVec2(mp.x, my), ImVec2(mp.x + mw * fill, my + mh), mcol, 3.0f * ui_scale);
            }
            mdl->AddRect(ImVec2(mp.x, my), ImVec2(mp.x + mw, my + mh), to_imu32(theme.border), 3.0f * ui_scale);
            ImGui::Dummy(ImVec2(mw, mh));
        }

        if (!state.voice.speakers.empty()) {
            ImGui::SameLine();
            ImGui::SetCursorPosY(text_y);
            std::string spk;
            for (size_t i = 0; i < state.voice.speakers.size() && i < 3; ++i) {
                if (i > 0) spk += ", ";
                spk += state.voice.speakers[i];
            }
            ImGui::TextColored(theme.green, "| %s", spk.c_str());
        } else if (state.voice.transmitting) {
            ImGui::SameLine();
            ImGui::SetCursorPosY(text_y);
            ImGui::TextColored(theme.green, "| %s", tr(lang, "Speaking...", "Falando...", "Hablando..."));
        }

        static char ptt_lbl[32];
        {
            const int vk = state.profile.voice_ptt_vk;
            const char* kname = "V";
            if (vk >= 'A' && vk <= 'Z') {
                static char kch[2] = {};
                kch[0] = static_cast<char>(vk);
                kch[1] = '\0';
                kname = kch;
            } else if (vk == 0x12 || vk == 0xA4) kname = "Alt";
            else if (vk == 0x10 || vk == 0xA0) kname = "Shift";
            std::snprintf(ptt_lbl, sizeof(ptt_lbl), "PTT: %s", kname);
        }
        const char* mic_lbl = state.voice.mic_muted
            ? tr(lang, "Mic Off##VMic", "Mic Mudo##VMic", "Mic Mute##VMic")
            : tr(lang, "Mic On##VMic", "Mic On##VMic", "Mic On##VMic");
        const char* deaf_lbl = state.voice.deafened
            ? tr(lang, "Audio Off##VDeaf", "Áudio Off##VDeaf", "Audio Off##VDeaf")
            : tr(lang, "Audio On##VDeaf", "Áudio On##VDeaf", "Audio On##VDeaf");
        const char* leave_lbl = tr(lang, "Leave##VLeave", "Sair##VLeave", "Salir##VLeave");

        const float pad_x = ImGui::GetStyle().FramePadding.x * 2.0f;
        const float item_gap = ImGui::GetStyle().ItemSpacing.x;
        const float vol_w = std::round(86.0f * ui_scale);
        const float ptt_w = ImGui::CalcTextSize(ptt_lbl).x + std::round(6.0f * ui_scale);
        const float mic_w = ImGui::CalcTextSize(mic_lbl, nullptr, true).x + pad_x;
        const float deaf_w = ImGui::CalcTextSize(deaf_lbl, nullptr, true).x + pad_x;
        const float leave_w = ImGui::CalcTextSize(leave_lbl, nullptr, true).x + pad_x;
        const float right_group_w = ptt_w + mic_w + deaf_w + vol_w + leave_w + item_gap * 4.0f + std::round(12.0f * ui_scale);
        const float ctrl_y = std::round(4.0f * ui_scale) + std::max(0.0f, std::round((inner_h - ImGui::GetFrameHeight()) * 0.5f));
        const float right_start = total_w - right_group_w;
        if (right_start > ImGui::GetCursorPosX() + 12.0f) {
            ImGui::SameLine(right_start);
        } else {
            ImGui::SameLine();
        }
        ImGui::SetCursorPosY(text_y);
        ImGui::TextColored(state.voice.transmitting ? theme.green : theme.muted, "%s", ptt_lbl);
        ImGui::SameLine();
        ImGui::SetCursorPosY(ctrl_y);
        ImGui::PushStyleColor(ImGuiCol_Button, state.voice.mic_muted ? theme.red : theme.card_bg);
        if (ImGui::SmallButton(mic_lbl)) {
            if (callbacks.on_voice_toggle_mic) callbacks.on_voice_toggle_mic(!state.voice.mic_muted);
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::SetCursorPosY(ctrl_y);
        ImGui::PushStyleColor(ImGuiCol_Button, state.voice.deafened ? theme.red : theme.card_bg);
        if (ImGui::SmallButton(deaf_lbl)) {
            if (callbacks.on_voice_toggle_deafen) callbacks.on_voice_toggle_deafen(!state.voice.deafened);
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::SetCursorPosY(ctrl_y);
        ImGui::SetNextItemWidth(vol_w);
        int vol_pct = static_cast<int>(std::lround(state.voice.volume * 100.0f));
        if (ImGui::SliderInt("##VoiceVol", &vol_pct, 0, 200, "%d%%")) {
            if (callbacks.on_voice_volume_changed) callbacks.on_voice_volume_changed(static_cast<float>(vol_pct) / 100.0f);
        }
        ImGui::SameLine();
        ImGui::SetCursorPosY(ctrl_y);
        if (ImGui::SmallButton(leave_lbl)) {
            if (callbacks.on_voice_leave) callbacks.on_voice_leave();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        ImGui::Dummy(ImVec2(0.0f, 3.0f));
    }

    // Fightcade 2-style Left Sidebar ("Your Rooms" / Joined Game Channels)
    float content_w = total_w;
    const bool show_rooms_rail = (state.active_tab == MainTab::Channels && !state.joined_channels.empty());
    const float rail_w = show_rooms_rail ? std::round(168.0f * ui_scale) : 0.0f;
    if (show_rooms_rail) {
        const float rail_h = ImGui::GetContentRegionAvail().y;
        ImGui::BeginChild("##JoinedRoomsRail", ImVec2(rail_w, rail_h), true);
        {
            const float inner_rw = ImGui::GetContentRegionAvail().x;
            ImGui::TextColored(theme.accent, "%s", tr(lang, "YOUR ROOMS", "SUAS SALAS", "TUS SALAS"));
            ImGui::Separator();
            ImGui::Spacing();

            // "+ Games" browse button
            if (ImGui::Button(tr(lang, "+ Games##RailAdd", "+ Jogos##RailAdd", "+ Juegos##RailAdd"), ImVec2(inner_rw, std::max(26.0f, std::round(28.0f * ui_scale))))) {
                state.channel_lobby_open = false;
            }
            ImGui::Spacing();

            std::string remove_stem;
            std::string cur_stem_lc = state.channel_lobby_game.empty()
                ? std::string{}
                : std::filesystem::path(state.channel_lobby_game).stem().string();
            for (char& c : cur_stem_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

            for (size_t ri = 0; ri < state.joined_channels.size(); ++ri) {
                const auto& jc = state.joined_channels[ri];
                std::string jc_lc = jc.stem;
                for (char& c : jc_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const bool is_active = state.channel_lobby_open && (jc_lc == cur_stem_lc);

                int pcount = 0;
                for (const auto& p : state.players) {
                    if (!p.channel.empty()) {
                        std::string pc = p.channel;
                        for (char& c : pc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (pc == jc_lc) ++pcount;
                    }
                }

                ImGui::PushID(static_cast<int>(5000 + ri));
                ImDrawList* rdl = ImGui::GetWindowDrawList();
                const ImVec2 rp0 = ImGui::GetCursorScreenPos();
                const float rh = std::max(36.0f, std::round(40.0f * ui_scale));
                const float close_w = std::round(18.0f * ui_scale);
                const bool clicked = ImGui::InvisibleButton("##RailRoomBtn", ImVec2(inner_rw - close_w - 2.0f, rh));
                const bool hov = ImGui::IsItemHovered();

                ImGui::SameLine(0.0f, 2.0f);
                const bool x_clicked = ImGui::Button("x##RailLeave", ImVec2(close_w, rh));

                rdl->AddRectFilled(rp0, ImVec2(rp0.x + inner_rw - close_w - 2.0f, rp0.y + rh),
                    is_active ? to_imu32(theme.sel_bg) : (hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)), 6.0f);
                rdl->AddRect(rp0, ImVec2(rp0.x + inner_rw - close_w - 2.0f, rp0.y + rh),
                    is_active ? to_imu32(theme.accent) : to_imu32(theme.border), 6.0f, 0, is_active ? 1.5f : 1.0f);

                const float th_sz = rh - 8.0f;
                const ImVec2 th0(rp0.x + 4.0f, rp0.y + 4.0f);
                const ImVec2 th1(th0.x + th_sz, th0.y + th_sz);
                if (SDL_Texture* tex = atlas.thumbnail(jc.stem)) {
                    rdl->AddImageRounded(reinterpret_cast<ImTextureID>(tex), th0, th1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 4.0f);
                } else {
                    rdl->AddRectFilled(th0, th1, to_imu32(theme.panel_bg), 4.0f);
                }

                const float tx = th1.x + 6.0f;
                const float max_tx = rp0.x + inner_rw - close_w - 6.0f;
                rdl->PushClipRect(ImVec2(tx, rp0.y + 2.0f), ImVec2(std::max(tx + 10.0f, max_tx), rp0.y + rh - 2.0f), true);
                rdl->AddText(ImVec2(tx, rp0.y + 4.0f), is_active ? to_imu32(theme.accent) : to_imu32(theme.text), jc.stem.c_str());
                char pc_buf[32];
                std::snprintf(pc_buf, sizeof(pc_buf), "%d %s", pcount, tr(lang, "online", "online", "online"));
                rdl->AddText(ImVec2(tx, rp0.y + rh - ImGui::GetTextLineHeight() - 3.0f), pcount > 0 ? to_imu32(theme.green) : to_imu32(theme.muted), pc_buf);
                rdl->PopClipRect();

                if (jc.unread_count > 0 && !is_active) {
                    char ub[16];
                    std::snprintf(ub, sizeof(ub), "%d", std::min(99, jc.unread_count));
                    const ImVec2 uts = ImGui::CalcTextSize(ub);
                    const float ubw = std::max(uts.x + 8.0f, 18.0f);
                    const float ubh = ImGui::GetTextLineHeight() + 2.0f;
                    const float ux0 = rp0.x + inner_rw - close_w - ubw - 6.0f;
                    const float uy0 = rp0.y + (rh - ubh) * 0.5f;
                    rdl->AddRectFilled(ImVec2(ux0, uy0), ImVec2(ux0 + ubw, uy0 + ubh), to_imu32(theme.accent), ubh * 0.5f);
                    rdl->AddText(ImVec2(ux0 + (ubw - uts.x) * 0.5f, uy0 + 1.0f), IM_COL32(10, 14, 20, 255), ub);
                }

                if (clicked) {
                    state.joined_channels[ri].unread_count = 0;
                    state.channel_lobby_game = jc.game;
                    state.channel_lobby_rom_path = jc.rom_path;
                    state.channel_lobby_open = true;
                    state.scroll_channel_chat = true;
                    if (callbacks.on_channel_changed) callbacks.on_channel_changed(jc.stem);
                }
                if (x_clicked) {
                    remove_stem = jc.stem;
                }
                ImGui::PopID();
            }

            if (!remove_stem.empty()) {
                std::string rm_lc = remove_stem;
                for (char& c : rm_lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                state.joined_channels.erase(
                    std::remove_if(state.joined_channels.begin(), state.joined_channels.end(), [&](const LobbyState::JoinedChannel& jc) {
                        std::string a = jc.stem;
                        for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        return a == rm_lc;
                    }),
                    state.joined_channels.end()
                );
                if (rm_lc == cur_stem_lc) {
                    if (!state.joined_channels.empty()) {
                        const auto& next = state.joined_channels.front();
                        state.channel_lobby_game = next.game;
                        state.channel_lobby_rom_path = next.rom_path;
                        state.channel_lobby_open = true;
                        if (callbacks.on_channel_changed) callbacks.on_channel_changed(next.stem);
                    } else {
                        state.channel_lobby_open = false;
                        if (callbacks.on_channel_changed) callbacks.on_channel_changed("");
                    }
                }
            }
        }
        ImGui::EndChild();
        ImGui::SameLine(0.0f, gap);
        ImGui::BeginGroup();
        content_w = std::max(360.0f, total_w - rail_w - gap);
    }

    auto is_translated_item = [](const std::string& full_path) -> bool {
        std::string lp = full_path;
        for (char& c : lp) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        static constexpr const char* kFolderHints[] = {
            "\\traduzidas\\", "/traduzidas/",
            "\\translated\\", "/translated/",
            "\\pt-br\\", "/pt-br/",
            "\\ptbr\\", "/ptbr/",
            "\\traducao\\", "/traducao/",
            "\\tradução\\", "/tradução/"
        };
        for (const char* hint : kFolderHints) {
            if (lp.find(hint) != std::string::npos) return true;
        }
        std::string fn = std::filesystem::path(full_path).filename().string();
        for (char& c : fn) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        static constexpr const char* kTags[] = {
            "(pt-br)", "[pt-br]", "(ptbr)", "[ptbr]",
            "(br)", "[br]", "(pt)", "[pt]",
            "[t+por", "[t-por", "(traduzido)", "[traduzido]",
            "(traducao)", "[traducao]", "(tradução)", "[tradução]",
            "(es)", "[es]", "[t+spa", "[t-spa"
        };
        for (const char* tag : kTags) {
            if (fn.find(tag) != std::string::npos) return true;
        }
        return false;
    };

    // Post-Match 1v1 Result Report Banner (feeds Rankings)
    if (state.post_match_report.active && !state.post_match_report.opponent.empty()) {
        const float pm_h = std::max(std::round(42.0f * ui_scale), ImGui::GetTextLineHeight() + 16.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(theme.panel_bg.x, theme.panel_bg.y, theme.panel_bg.z, 0.96f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.98f, 0.78f, 0.22f, 0.85f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 7.0f);
        if (ImGui::BeginChild("##PostMatchReportBanner", ImVec2(content_w, pm_h), true, ImGuiWindowFlags_NoScrollbar)) {
            ImGui::SetCursorPosY((pm_h - ImGui::GetTextLineHeight()) * 0.5f);
            ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.22f, 1.0f), "%s",
                tr(lang, "MATCH RESULT:", "RESULTADO 1x1:", "RESULTADO 1x1:"));
            ImGui::SameLine(0.0f, 6.0f);
            const std::string gstem = state.post_match_report.game.empty()
                ? "SNES"
                : std::filesystem::path(state.post_match_report.game).stem().string();
            ImGui::TextColored(theme.text, "%s vs %s", gstem.c_str(), state.post_match_report.opponent.c_str());

            const char* w_lbl = tr(lang, "I Won##PmWin", "Eu Venci##PmWin", "Gane##PmWin");
            const char* l_lbl = tr(lang, "Opponent Won##PmLose", "Oponente Venceu##PmLose", "Gano Rival##PmLose");
            const char* s_lbl = tr(lang, "Skip##PmSkip", "Ignorar##PmSkip", "Omitir##PmSkip");
            const float bw1 = ImGui::CalcTextSize("Eu Venci").x + 22.0f;
            const float bw2 = ImGui::CalcTextSize("Oponente Venceu").x + 22.0f;
            const float bw3 = ImGui::CalcTextSize("Ignorar").x + 20.0f;
            const float rx = content_w - (bw1 + bw2 + bw3 + 28.0f);
            if (rx > ImGui::GetCursorPosX() + 12.0f) {
                ImGui::SameLine(rx);
                ImGui::SetCursorPosY((pm_h - (ImGui::GetTextLineHeight() + 8.0f)) * 0.5f);
                if (ImGui::Button(w_lbl, ImVec2(bw1, 0.0f))) {
                    if (callbacks.on_report_1v1_result) {
                        callbacks.on_report_1v1_result(gstem, state.profile.nickname, state.post_match_report.opponent);
                    } else {
                        state.post_match_report.active = false;
                    }
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::Button(l_lbl, ImVec2(bw2, 0.0f))) {
                    if (callbacks.on_report_1v1_result) {
                        callbacks.on_report_1v1_result(gstem, state.post_match_report.opponent, state.profile.nickname);
                    } else {
                        state.post_match_report.active = false;
                    }
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::Button(s_lbl, ImVec2(bw3, 0.0f))) {
                    state.post_match_report.active = false;
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        ImGui::Spacing();
    }

    // Incoming Invite Banner (1-click Accept / Dismiss)
    if (state.pending_invite.active) {
        const float inv_h = std::max(std::round(40.0f * ui_scale), ImGui::GetTextLineHeight() + 14.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(theme.accent.x * 0.22f, theme.accent.y * 0.22f, theme.accent.z * 0.22f, 0.92f));
        ImGui::PushStyleColor(ImGuiCol_Border, theme.accent);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 7.0f);
        if (ImGui::BeginChild("##PendingInviteBanner", ImVec2(content_w, inv_h), true, ImGuiWindowFlags_NoScrollbar)) {
            ImGui::SetCursorPosY((inv_h - ImGui::GetTextLineHeight()) * 0.5f);
            ImGui::TextColored(theme.accent, "%s", tr(lang, "INVITE:", "CONVITE:", "INVITACIÓN:"));
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::TextColored(theme.text, "%s - %s (%s)",
                state.pending_invite.from_name.c_str(),
                state.pending_invite.game.empty() ? "SNES" : state.pending_invite.game.c_str(),
                state.pending_invite.mode.c_str());
            const float btn_w = std::round(86.0f * ui_scale);
            const float right_btn_x = content_w - (btn_w * 2.0f) - 18.0f;
            if (right_btn_x > ImGui::GetCursorPosX() + 12.0f) {
                ImGui::SameLine(right_btn_x);
                ImGui::SetCursorPosY((inv_h - (ImGui::GetTextLineHeight() + 8.0f)) * 0.5f);
                if (ImGui::Button(tr(lang, "Join##InvAcc", "Entrar##InvAcc", "Unirse##InvAcc"), ImVec2(btn_w, 0.0f))) {
                    if (callbacks.on_accept_invite) {
                        callbacks.on_accept_invite(state.pending_invite);
                    } else {
                        state.pending_invite.active = false;
                    }
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::Button(tr(lang, "Ignore##InvIgn", "Ignorar##InvIgn", "Ignorar##InvIgn"), ImVec2(btn_w, 0.0f))) {
                    state.pending_invite.active = false;
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        ImGui::Spacing();
    }

    // Featured Arena Event Banner ("Jogo em Destaque") on Games / Translated tabs
    if ((state.active_tab == MainTab::Channels || state.active_tab == MainTab::Translated)
        && !state.channel_lobby_open
        && state.featured_event.active
        && !state.featured_event.game.empty()) {
        const float ev_h = std::max(std::round(42.0f * ui_scale), ImGui::GetTextLineHeight() + 16.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(theme.panel_bg.x, theme.panel_bg.y, theme.panel_bg.z, 0.96f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(theme.accent.x, theme.accent.y, theme.accent.z, 0.72f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        if (ImGui::BeginChild("##FeaturedEventBanner", ImVec2(content_w, ev_h), true, ImGuiWindowFlags_NoScrollbar)) {
            const float text_y = (ev_h - ImGui::GetTextLineHeight()) * 0.5f;
            ImGui::SetCursorPosY(text_y);
            ImGui::TextColored(theme.accent, "[%s]", state.featured_event.title.empty()
                ? tr(lang, "FEATURED", "DESTAQUE", "DESTACADO")
                : state.featured_event.title.c_str());
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::TextColored(theme.text, "%s", state.featured_event.game.c_str());
            if (!state.featured_event.schedule.empty()) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.22f, 1.0f), "%s", state.featured_event.schedule.c_str());
            }
            if (!state.featured_event.note.empty() && content_w > 780.0f) {
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::TextColored(theme.muted, "- %s", state.featured_event.note.c_str());
            }
            const char* go_lbl = tr(lang, "Play Now##FeatGo", "Jogar Agora##FeatGo", "Jugar Ahora##FeatGo");
            const float go_w = ImGui::CalcTextSize(go_lbl).x + std::round(24.0f * ui_scale);
            const float go_x = content_w - go_w - 12.0f;
            if (go_x > ImGui::GetCursorPosX() + 10.0f) {
                ImGui::SameLine(go_x);
                ImGui::SetCursorPosY((ev_h - (ImGui::GetTextLineHeight() + 8.0f)) * 0.5f);
                if (ImGui::Button(go_lbl, ImVec2(go_w, 0.0f))) {
                    const std::string& fmode = state.featured_event.mode;
                    if (fmode == "KOTH") {
                        state.active_tab = MainTab::Koth;
                    } else if (fmode == "SPEEDRUN") {
                        state.active_tab = MainTab::Speedrun;
                    } else if (fmode == "TRANSLATED") {
                        state.active_tab = MainTab::Translated;
                        std::snprintf(state.channel_search, sizeof(state.channel_search), "%s", state.featured_event.game.c_str());
                    } else {
                        state.active_tab = MainTab::Channels;
                        std::snprintf(state.channel_search, sizeof(state.channel_search), "%s", state.featured_event.game.c_str());
                    }
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        ImGui::Spacing();
    }

    if ((state.active_tab == MainTab::Channels || state.active_tab == MainTab::Translated) && !state.channel_lobby_open) {
        const bool want_translated = (state.active_tab == MainTab::Translated);
        std::vector<ChannelRomItem> ch_items;
        ch_items.reserve(all_rom_items.size());
        for (const auto& r : all_rom_items) {
            if (is_translated_item(r.full_path) == want_translated) {
                ch_items.push_back({r.title, r.full_path});
            }
        }
        render_channels_view(state, ch_items, atlas, theme, callbacks, ui_scale, gap);
    } else if (state.active_tab == MainTab::Speedrun) {
        const std::string sr_sel_title = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].title;
        const std::string sr_sel_path = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].full_path;
        render_speedrun_view(state, sr_sel_title, sr_sel_path, atlas, theme, callbacks, ui_scale, gap, is_widescreen);
    } else if (state.active_tab == MainTab::Koth) {
        const std::string k_sel_title = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].title;
        const std::string k_sel_path = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].full_path;
        render_koth_view(state, k_sel_title, k_sel_path, atlas, theme, callbacks, ui_scale, gap, is_widescreen);
    } else if (state.active_tab == MainTab::Tournaments) {
        const float body_h = std::max(260.0f, ImGui::GetContentRegionAvail().y - 4.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        if (ImGui::BeginChild("##TournamentsRoot", ImVec2(content_w, body_h), true)) {
            if (!state.tournament.active) {
                ImGui::TextColored(theme.accent, "%s", tr(lang, "TOURNAMENTS & BRACKETS", "TORNEIOS E CHAVES", "TORNEOS Y LLAVES"));
                ImGui::Separator();
                ImGui::Spacing();

                // Create Tournament box
                ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
                const float create_box_h = std::max(std::round(134.0f * ui_scale), ImGui::GetTextLineHeight() * 4.0f + 58.0f);
                if (ImGui::BeginChild("##CreateTourneyBox", ImVec2(0.0f, create_box_h), true, ImGuiWindowFlags_NoScrollbar)) {
                    ImGui::TextColored(theme.text, "%s", tr(lang, "Create Single-Elimination Tournament", "Criar Torneio Mata-Mata", "Crear Torneo Eliminación Directa"));
                    ImGui::Spacing();
                    const float inner_w = ImGui::GetContentRegionAvail().x;
                    const float field_gap = 8.0f;
                    const float name_w = std::floor((inner_w - field_gap) * 0.48f);
                    const float game_w = std::max(120.0f, inner_w - name_w - field_gap);
                    ImGui::SetNextItemWidth(name_w);
                    ImGui::InputTextWithHint("##TnName", tr(lang, "Tournament name...", "Nome do torneio...", "Nombre del torneo..."), state.tourney_create_name, sizeof(state.tourney_create_name));
                    ImGui::SameLine(0.0f, field_gap);
                    ImGui::SetNextItemWidth(game_w);
                    ImGui::InputTextWithHint("##TnGame", tr(lang, "Game (e.g. UMK3)...", "Jogo (ex: UMK3)...", "Juego (ej: UMK3)..."), state.tourney_create_game, sizeof(state.tourney_create_game));

                    ImGui::Spacing();
                    const char* kSizes[] = {
                        tr(lang, "4 Players", "4 Jogadores", "4 Jugadores"),
                        tr(lang, "8 Players", "8 Jogadores", "8 Jugadores"),
                        tr(lang, "16 Players", "16 Jogadores", "16 Jugadores")
                    };
                    static constexpr int kSizeVals[] = {4, 8, 16};
                    ImGui::SetNextItemWidth(std::round(135.0f * ui_scale));
                    ImGui::Combo("##TnSize", &state.tourney_create_max_idx, kSizes, 3);
                    ImGui::SameLine(0.0f, field_gap);
                    static constexpr const char* kModes[] = {"P2P", "RELAY"};
                    ImGui::SetNextItemWidth(std::round(95.0f * ui_scale));
                    ImGui::Combo("##TnMode", &state.tourney_create_mode_idx, kModes, 2);
                    ImGui::SameLine(0.0f, field_gap);
                    ImGui::SetNextItemWidth(std::round(150.0f * ui_scale));
                    ImGui::SliderInt("##TnDel", &state.tourney_create_delay, 0, 7, tr(lang, "Delay: %d f", "Delay: %d f", "Delay: %d f"));
                    ImGui::SameLine(0.0f, field_gap);
                    const float btn_w = std::round(170.0f * ui_scale);
                    const float right_x = ImGui::GetWindowContentRegionMax().x - btn_w;
                    if (right_x > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + field_gap) {
                        ImGui::SetCursorPosX(right_x);
                    }
                    if (ImGui::Button(tr(lang, "Create Tournament##TnCreateBtn", "Criar Torneio##TnCreateBtn", "Crear Torneo##TnCreateBtn"), ImVec2(btn_w, 0.0f))) {
                        const std::string tname = state.tourney_create_name[0] ? state.tourney_create_name : "Super Bbattle Cup";
                        const std::string tgame = state.tourney_create_game[0] ? state.tourney_create_game : "Ultimate Mortal Kombat 3";
                        const int max_p = kSizeVals[std::clamp(state.tourney_create_max_idx, 0, 2)];
                        const std::string tmode = kModes[std::clamp(state.tourney_create_mode_idx, 0, 1)];
                        if (callbacks.on_tourney_create) {
                            callbacks.on_tourney_create(tname, tgame, max_p, state.tourney_create_delay, tmode);
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::Spacing();

                ImGui::TextColored(theme.accent, "%s (%zu)",
                    tr(lang, "ACTIVE TOURNAMENTS", "TORNEIOS ATIVOS", "TORNEOS ACTIVOS"),
                    state.tournaments.size());
                ImGui::Spacing();

                if (state.tournaments.empty()) {
                    ImGui::TextColored(theme.muted, "%s", tr(lang,
                        "No tournaments created yet. Create one above and invite players to fill the bracket!",
                        "Nenhum torneio criado ainda. Crie um acima e convide a galera para fechar a chave!",
                        "Aun no hay torneos creados. Crea uno arriba e invita jugadores!"));
                } else {
                    for (size_t i = 0; i < state.tournaments.size(); ++i) {
                        const auto& t = state.tournaments[i];
                        ImGui::PushID(static_cast<int>(15000 + i));
                        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
                        if (ImGui::BeginChild("##TnRow", ImVec2(0.0f, 52.0f), true, ImGuiWindowFlags_NoScrollbar)) {
                            ImGui::SetCursorPosY(14.0f);
                            ImGui::TextColored(theme.text, "%s", t.name.c_str());
                            ImGui::SameLine(0.0f, 10.0f);
                            ImGui::TextColored(theme.sub, "- %s", t.game.c_str());
                            ImGui::SameLine(0.0f, 10.0f);
                            ImGui::TextColored(theme.accent, "[%d/%d]", t.count, t.max_players);
                            ImGui::SameLine(0.0f, 10.0f);
                            if (t.status == "FINISHED" && !t.champion.empty()) {
                                ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.22f, 1.0f), "CHAMP: %s", t.champion.c_str());
                            } else {
                                ImGui::TextColored(t.status == "OPEN" ? theme.green : theme.accent, "%s", t.status.c_str());
                            }
                            const float bx = ImGui::GetWindowWidth() - 106.0f;
                            if (bx > ImGui::GetCursorPosX() + 12.0f) {
                                ImGui::SameLine(bx);
                                ImGui::SetCursorPosY(10.0f);
                                if (ImGui::Button(t.status == "OPEN"
                                    ? tr(lang, "Join##TnJoin", "Entrar##TnJoin", "Unirse##TnJoin")
                                    : tr(lang, "View##TnView", "Ver Chave##TnView", "Ver##TnView"), ImVec2(90.0f, 28.0f))) {
                                    if (callbacks.on_tourney_join) callbacks.on_tourney_join(t.id);
                                }
                            }
                        }
                        ImGui::EndChild();
                        ImGui::PopStyleColor();
                        ImGui::PopID();
                    }
                }
            } else {
                // Inside Tournament Bracket View
                const auto& tn = state.tournament;
                ImGui::TextColored(theme.accent, "%s", tn.name.c_str());
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::TextColored(theme.sub, "- %s (%s, D%d)", tn.game.c_str(), tn.mode.c_str(), tn.delay_frames);
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::TextColored(tn.status == "OPEN" ? theme.green : ImVec4(0.98f, 0.78f, 0.22f, 1.0f), "[%s]", tn.status.c_str());

                const bool is_host = (tn.host_name == state.profile.nickname);
                if (is_host && tn.status == "OPEN" && tn.players.size() >= 2) {
                    ImGui::SameLine(0.0f, 14.0f);
                    if (ImGui::Button(tr(lang, "Start Bracket##TnStart", "Iniciar Chave##TnStart", "Iniciar Llave##TnStart"))) {
                        if (callbacks.on_tourney_start) callbacks.on_tourney_start();
                    }
                }
                ImGui::SameLine(0.0f, 10.0f);
                if (ImGui::Button(tr(lang, "Leave##TnLeave", "Sair##TnLeave", "Salir##TnLeave"))) {
                    if (callbacks.on_tourney_leave) callbacks.on_tourney_leave();
                }

                if (tn.status == "FINISHED" && !tn.champion.empty()) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.22f, 1.0f), "%s: %s !",
                        tr(lang, "CHAMPION", "CAMPEAO", "CAMPEON"), tn.champion.c_str());
                }
                ImGui::Separator();
                ImGui::Spacing();

                if (tn.status == "OPEN") {
                    ImGui::TextColored(theme.text, "%s (%zu/%d):",
                        tr(lang, "Registered Players", "Jogadores Inscritos", "Jugadores Inscritos"),
                        tn.players.size(), tn.max_players);
                    ImGui::Spacing();
                    for (size_t i = 0; i < tn.players.size(); ++i) {
                        ImGui::BulletText("%s%s", tn.players[i].c_str(),
                            tn.players[i] == tn.host_name ? " (HOST)" : "");
                    }
                    ImGui::Spacing();
                    ImGui::TextColored(theme.muted, "%s", tr(lang,
                        "Waiting for the host to start the bracket (min. 2 players).",
                        "Aguardando o host iniciar a chave (min. 2 jogadores).",
                        "Esperando a que el host inicie la llave (min. 2 jugadores)."));
                } else {
                    int max_round = 0;
                    for (const auto& m : tn.matches) {
                        if (m.round_idx > max_round) max_round = m.round_idx;
                    }
                    const int num_rounds = max_round + 1;
                    const float col_w = std::max(210.0f, (ImGui::GetContentRegionAvail().x - gap * (num_rounds - 1)) / std::max(1, num_rounds));
                    const float br_h = std::max(180.0f, ImGui::GetContentRegionAvail().y - 6.0f);

                    for (int r = 0; r < num_rounds; ++r) {
                        if (r > 0) ImGui::SameLine(0.0f, gap);
                        ImGui::PushID(16000 + r);
                        if (ImGui::BeginChild("##RoundCol", ImVec2(col_w, br_h), false)) {
                            const char* rname = (r == max_round)
                                ? tr(lang, "FINAL", "FINAL", "FINAL")
                                : (r == max_round - 1
                                    ? tr(lang, "SEMIFINALS", "SEMIFINAIS", "SEMIFINALES")
                                    : tr(lang, "ROUND", "RODADA", "RONDA"));
                            if (r < max_round - 1) {
                                ImGui::TextColored(theme.accent, "%s %d", rname, r + 1);
                            } else {
                                ImGui::TextColored(theme.accent, "%s", rname);
                            }
                            ImGui::Spacing();
                            for (const auto& m : tn.matches) {
                                if (m.round_idx != r) continue;
                                ImGui::PushID(m.match_idx);
                                ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
                                const float card_h = (!m.winner.empty() || m.p1.empty() || m.p2.empty() || m.p1 == "BYE" || m.p2 == "BYE") ? 64.0f : 94.0f;
                                if (ImGui::BeginChild("##BrMatch", ImVec2(col_w - 6.0f, card_h), true, ImGuiWindowFlags_NoScrollbar)) {
                                    const bool p1_win = (!m.winner.empty() && m.winner == m.p1);
                                    const bool p2_win = (!m.winner.empty() && m.winner == m.p2);
                                    ImGui::TextColored(p1_win ? theme.green : (m.p1.empty() ? theme.muted : theme.text),
                                        "%s", m.p1.empty() ? "---" : m.p1.c_str());
                                    ImGui::TextColored(p2_win ? theme.green : (m.p2.empty() ? theme.muted : theme.text),
                                        "%s", m.p2.empty() ? "---" : m.p2.c_str());
                                    const bool can_act = (m.winner.empty() && !m.p1.empty() && !m.p2.empty() && m.p1 != "BYE" && m.p2 != "BYE" &&
                                        (is_host || state.profile.nickname == m.p1 || state.profile.nickname == m.p2));
                                    if (can_act) {
                                        if (ImGui::SmallButton(tr(lang, "Play##TmP", "Jogar##TmP", "Jugar##TmP"))) {
                                            if (callbacks.on_tourney_start_match) callbacks.on_tourney_start_match(m.round_idx, m.match_idx);
                                        }
                                        ImGui::SameLine(0.0f, 4.0f);
                                        if (ImGui::SmallButton("P1 W##Tm1")) {
                                            if (callbacks.on_tourney_report) callbacks.on_tourney_report(m.round_idx, m.match_idx, "P1");
                                        }
                                        ImGui::SameLine(0.0f, 4.0f);
                                        if (ImGui::SmallButton("P2 W##Tm2")) {
                                            if (callbacks.on_tourney_report) callbacks.on_tourney_report(m.round_idx, m.match_idx, "P2");
                                        }
                                    }
                                }
                                ImGui::EndChild();
                                ImGui::PopStyleColor();
                                ImGui::Spacing();
                                ImGui::PopID();
                            }
                        }
                        ImGui::EndChild();
                        ImGui::PopID();
                    }
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    } else if (state.active_tab == MainTab::Friends) {
        auto to_lower = [](std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        };
        auto is_friend = [&](const std::string& name) {
            const std::string nl = to_lower(name);
            for (const auto& f : state.profile.friends) {
                if (to_lower(f) == nl) return true;
            }
            return false;
        };
        const float body_h = std::max(240.0f, ImGui::GetContentRegionAvail().y - 4.0f);
        const float left_w = std::clamp(content_w * 0.38f, 260.0f, 420.0f);
        const float right_w = std::max(260.0f, content_w - left_w - gap);

        // Left: Friends list + Quick add from Online Players
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        if (ImGui::BeginChild("##FriendsListCol", ImVec2(left_w, body_h), true)) {
            ImGui::TextColored(theme.accent, "%s (%zu)",
                tr(lang, "MY FRIENDS", "MEUS AMIGOS", "MIS AMIGOS"),
                state.profile.friends.size());
            ImGui::Separator();
            ImGui::Spacing();

            if (state.profile.friends.empty()) {
                ImGui::TextWrapped("%s", tr(lang,
                    "No friends added yet. Add online players below to see when they are online, send DMs, and invite them in 1 click!",
                    "Nenhum amigo adicionado ainda. Adicione jogadores online abaixo para ver o status, mandar DM e convidar em 1 clique!",
                    "Aún no tienes amigos. ¡Añade jugadores en línea abajo para ver su estado, enviar DMs e invitar en 1 clic!"));
            } else {
                for (size_t i = 0; i < state.profile.friends.size(); ++i) {
                    const std::string fname = state.profile.friends[i];
                    const std::string fl = to_lower(fname);
                    const PlayerInfo* online_p = nullptr;
                    for (const auto& p : state.players) {
                        if (to_lower(p.name) == fl) {
                            online_p = &p;
                            break;
                        }
                    }
                    int unread = 0;
                    auto dt = state.dm_threads.find(fl);
                    if (dt != state.dm_threads.end()) unread = dt->second.unread_count;

                    ImGui::PushID(static_cast<int>(10000 + i));
                    const ImVec4 dot_col = online_p
                        ? (online_p->status == PlayerStatus::Playing ? ImVec4(0.98f, 0.78f, 0.22f, 1.0f) : theme.green)
                        : theme.muted;
                    const ImVec2 dot_pos = ImGui::GetCursorScreenPos();
                    const float dot_r = std::max(3.5f, std::round(4.0f * ui_scale));
                    const float line_mid_y = dot_pos.y + ImGui::GetTextLineHeight() * 0.5f;
                    ImGui::GetWindowDrawList()->AddCircleFilled(
                        ImVec2(dot_pos.x + dot_r + 1.0f, line_mid_y),
                        dot_r,
                        to_imu32(dot_col)
                    );
                    ImGui::Dummy(ImVec2(dot_r * 2.0f + 4.0f, ImGui::GetTextLineHeight()));
                    ImGui::SameLine(0.0f, 4.0f);
                    if (unread > 0) {
                        ImGui::TextColored(theme.accent, "%s [%d]", fname.c_str(), unread);
                    } else {
                        ImGui::TextColored(online_p ? theme.text : theme.muted, "%s", fname.c_str());
                    }
                    if (online_p && !online_p->channel.empty()) {
                        ImGui::SameLine(0.0f, 6.0f);
                        ImGui::TextColored(theme.sub, "(%s)", std::filesystem::path(online_p->channel).stem().string().c_str());
                    }

                    if (ImGui::SmallButton(tr(lang, "DM##FrDm", "DM##FrDm", "DM##FrDm"))) {
                        state.dm_target_name = fname;
                        if (dt != state.dm_threads.end()) dt->second.unread_count = 0;
                        state.dm_scroll_to_bottom = true;
                    }
                    if (online_p) {
                        ImGui::SameLine(0.0f, 4.0f);
                        if (ImGui::SmallButton(tr(lang, "Invite##FrInv", "Convidar##FrInv", "Invitar##FrInv"))) {
                            std::string inv_game = state.channel_lobby_open && !state.channel_lobby_game.empty()
                                ? std::filesystem::path(state.channel_lobby_game).stem().string()
                                : (state.hosted_game.empty() ? state.featured_event.game : state.hosted_game);
                            std::string inv_mode = state.koth_room.active
                                ? (state.koth_room.crew_mode ? "CREW" : "KOTH")
                                : "ROOM";
                            std::string inv_rid = state.koth_room.active ? state.koth_room.id : "";
                            if (callbacks.on_send_invite) {
                                callbacks.on_send_invite(online_p->name, inv_game, inv_mode, inv_rid);
                            }
                        }
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton(tr(lang, "Remove##FrRm", "Remover##FrRm", "Quitar##FrRm"))) {
                        if (callbacks.on_toggle_friend) callbacks.on_toggle_friend(fname);
                        ImGui::PopID();
                        break;
                    }
                    ImGui::Spacing();
                    ImGui::PopID();
                }
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextColored(theme.accent, "%s", tr(lang, "ONLINE PLAYERS", "JOGADORES ONLINE", "JUGADORES EN LÍNEA"));
            ImGui::Spacing();
            int shown_online = 0;
            for (size_t i = 0; i < state.players.size(); ++i) {
                const auto& p = state.players[i];
                if (p.is_self || is_friend(p.name)) continue;
                ++shown_online;
                ImGui::PushID(static_cast<int>(12000 + i));
                ImGui::TextColored(theme.text, "%s", p.name.c_str());
                ImGui::SameLine(0.0f, 8.0f);
                if (ImGui::SmallButton(tr(lang, "+ Friend##AddFr", "+ Amigo##AddFr", "+ Amigo##AddFr"))) {
                    if (callbacks.on_toggle_friend) callbacks.on_toggle_friend(p.name);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::SmallButton("DM##OnDm")) {
                    state.dm_target_name = p.name;
                    auto dt = state.dm_threads.find(to_lower(p.name));
                    if (dt != state.dm_threads.end()) dt->second.unread_count = 0;
                    state.dm_scroll_to_bottom = true;
                }
                ImGui::PopID();
            }
            if (shown_online == 0) {
                ImGui::TextColored(theme.muted, "%s", tr(lang, "No other players online right now.", "Nenhum outro jogador online no momento.", "No hay otros jugadores en línea ahora."));
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, gap);

        // Right: Direct Message (DM) chat thread
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        if (ImGui::BeginChild("##DmPanelCol", ImVec2(right_w, body_h), true)) {
            if (state.dm_target_name.empty()) {
                ImGui::TextColored(theme.muted, "%s", tr(lang,
                    "Select a friend or online player and click DM to start a private conversation.",
                    "Selecione um amigo ou jogador online e clique em DM para conversar em privado.",
                    "Selecciona un amigo o jugador en línea y haz clic en DM para conversar en privado."));
            } else {
                const std::string tkey = to_lower(state.dm_target_name);
                auto& thread = state.dm_threads[tkey];
                if (thread.peer_name.empty()) thread.peer_name = state.dm_target_name;
                thread.unread_count = 0;

                ImGui::TextColored(theme.accent, "%s: %s",
                    tr(lang, "DIRECT MESSAGE", "MENSAGEM PRIVADA", "MENSAJE PRIVADO"),
                    thread.peer_name.c_str());
                ImGui::Separator();

                const float msg_h = std::max(100.0f, ImGui::GetContentRegionAvail().y - 38.0f);
                if (ImGui::BeginChild("##DmMessages", ImVec2(0.0f, msg_h), false)) {
                    for (const auto& m : thread.messages) {
                        if (m.is_system) {
                            ImGui::TextColored(theme.muted, "[%s] %s", m.sender.c_str(), m.text.c_str());
                        } else {
                            const bool is_me = (m.sender == state.profile.nickname);
                            ImGui::TextColored(is_me ? theme.accent : ImVec4(0.98f, 0.78f, 0.22f, 1.0f), "[%s] %s:", m.timestamp.c_str(), m.sender.c_str());
                            ImGui::SameLine(0.0f, 6.0f);
                            ImGui::TextWrapped("%s", m.text.c_str());
                        }
                    }
                    if (state.dm_scroll_to_bottom) {
                        ImGui::SetScrollHereY(1.0f);
                        state.dm_scroll_to_bottom = false;
                    }
                }
                ImGui::EndChild();

                const float send_w = std::round(82.0f * ui_scale);
                ImGui::SetNextItemWidth(std::max(100.0f, ImGui::GetContentRegionAvail().x - send_w - 8.0f));
                const bool enter = ImGui::InputTextWithHint(
                    "##DmInputBox",
                    tr(lang, "Write a private message...", "Escreva uma mensagem privada...", "Escribe un mensaje privado..."),
                    state.dm_input,
                    sizeof(state.dm_input),
                    ImGuiInputTextFlags_EnterReturnsTrue
                );
                ImGui::SameLine(0.0f, 8.0f);
                const bool clicked_send = ImGui::Button(tr(lang, "Send##DmSend", "Enviar##DmSend", "Enviar##DmSend"), ImVec2(send_w, 0.0f));
                if ((enter || clicked_send) && state.dm_input[0] != '\0') {
                    if (callbacks.on_send_dm) {
                        callbacks.on_send_dm(thread.peer_name, state.dm_input);
                    }
                    state.dm_input[0] = '\0';
                    state.dm_scroll_to_bottom = true;
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    } else if (state.active_tab == MainTab::Rankings) {
        const float body_h = std::max(240.0f, ImGui::GetContentRegionAvail().y - 4.0f);
        const float hist_w = is_widescreen ? std::clamp(content_w * 0.34f, 260.0f, 420.0f) : 0.0f;
        const float board_w = (hist_w > 0.0f) ? (content_w - hist_w - gap) : content_w;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        if (ImGui::BeginChild("##RankingsBoardCol", ImVec2(board_w, body_h), true)) {
            ImGui::TextColored(theme.accent, "%s", tr(lang, "WINRATE & RANKINGS", "WINRATE E RANKINGS", "WINRATE Y RANKINGS"));
            ImGui::SameLine(0.0f, 12.0f);
            if (ImGui::SmallButton(tr(lang, "Refresh##RkRef", "Atualizar##RkRef", "Actualizar##RkRef"))) {
                if (callbacks.on_refresh_rankings) callbacks.on_refresh_rankings();
            }
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::SetNextItemWidth(std::clamp(board_w * 0.35f, 140.0f, 260.0f));
            ImGui::InputTextWithHint("##RkGameFilter",
                tr(lang, "Filter game (blank = Overall)...", "Filtrar jogo (vazio = Geral)...", "Filtrar juego (vacío = General)..."),
                state.rankings_game_filter, sizeof(state.rankings_game_filter));
            ImGui::Separator();
            ImGui::Spacing();

            // Select matching dataset
            std::vector<LobbyState::PlayerRankingEntry> rows;
            if (state.rankings_game_filter[0] == '\0') {
                rows = state.global_rankings;
            } else {
                std::string q = state.rankings_game_filter;
                for (char& c : q) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                for (const auto& kv : state.game_rankings) {
                    std::string gl = kv.first;
                    for (char& c : gl) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (gl.find(q) != std::string::npos) {
                        rows = kv.second;
                        ImGui::TextColored(theme.sub, "%s: %s", tr(lang, "Game", "Jogo", "Juego"), kv.first.c_str());
                        break;
                    }
                }
            }

            if (rows.empty()) {
                ImGui::TextWrapped("%s", tr(lang,
                    "No ranked matches recorded yet. Confirmed KOTH and online matches will appear here automatically!",
                    "Nenhuma partida ranqueada registrada ainda. Partidas confirmadas de KOTH e online aparecerão aqui automaticamente!",
                    "Aún no hay partidas clasificadas. ¡Las partidas confirmadas de KOTH y online aparecerán aquí automáticamente!"));
            } else if (ImGui::BeginTable("##RankingsTable", 6, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34.0f);
                ImGui::TableSetupColumn(tr(lang, "Player", "Jogador", "Jugador"), ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn(tr(lang, "W", "V", "V"), ImGuiTableColumnFlags_WidthFixed, 46.0f);
                ImGui::TableSetupColumn(tr(lang, "L", "D", "D"), ImGuiTableColumnFlags_WidthFixed, 46.0f);
                ImGui::TableSetupColumn("Win%", ImGuiTableColumnFlags_WidthFixed, 64.0f);
                ImGui::TableSetupColumn(tr(lang, "Streak", "Seq.", "Racha"), ImGuiTableColumnFlags_WidthFixed, 64.0f);
                ImGui::TableHeadersRow();
                for (size_t i = 0; i < rows.size(); ++i) {
                    const auto& r = rows[i];
                    const int total = r.wins + r.losses;
                    const float wr = total > 0 ? (100.0f * static_cast<float>(r.wins) / static_cast<float>(total)) : 0.0f;
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(i < 3 ? ImVec4(0.98f, 0.78f, 0.22f, 1.0f) : theme.sub, "%zu", i + 1);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextColored(r.name == state.profile.nickname ? theme.accent : theme.text, "%s", r.name.c_str());
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextColored(theme.green, "%d", r.wins);
                    ImGui::TableSetColumnIndex(3);
                    ImGui::TextColored(theme.muted, "%d", r.losses);
                    ImGui::TableSetColumnIndex(4);
                    ImGui::Text("%.0f%%", wr);
                    ImGui::TableSetColumnIndex(5);
                    ImGui::Text("%d (%d)", r.streak, r.best_streak);
                }
                ImGui::EndTable();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        if (hist_w > 0.0f) {
            ImGui::SameLine(0.0f, gap);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
            if (ImGui::BeginChild("##RankingsHistoryCol", ImVec2(hist_w, body_h), true)) {
                ImGui::TextColored(theme.accent, "%s", tr(lang, "RECENT MATCHES", "PARTIDAS RECENTES", "PARTIDAS RECIENTES"));
                ImGui::Separator();
                ImGui::Spacing();
                if (state.match_history.empty()) {
                    ImGui::TextColored(theme.muted, "%s", tr(lang, "No recent matches yet.", "Nenhuma partida recente ainda.", "Sin partidas recientes aún."));
                } else {
                    for (const auto& h : state.match_history) {
                        ImGui::TextColored(theme.green, "%s", h.winner.c_str());
                        ImGui::SameLine(0.0f, 4.0f);
                        ImGui::TextColored(theme.muted, "%s", tr(lang, "beat", "venceu", "venció a"));
                        ImGui::SameLine(0.0f, 4.0f);
                        ImGui::TextColored(theme.text, "%s", h.loser.c_str());
                        ImGui::TextColored(theme.sub, "%s - %s - %s",
                            h.game.c_str(), h.mode.c_str(), h.timestamp.c_str());
                        ImGui::Separator();
                    }
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }
    } else {
    // =========================================================================
    // PER-GAME LOBBY HEADER BAR (Back to Games + Title + Quick Actions)
    // =========================================================================
    const std::string ch_game_stem = state.channel_lobby_game.empty()
        ? std::string{}
        : std::filesystem::path(state.channel_lobby_game).stem().string();
    if (state.channel_lobby_open && !ch_game_stem.empty()) {
        const float hdr_h = std::max(std::round(46.0f * ui_scale), ImGui::GetTextLineHeight() + 20.0f);
        ImDrawList* hdl = ImGui::GetWindowDrawList();
        const ImVec2 hp0 = ImGui::GetCursorScreenPos();
        hdl->AddRectFilled(hp0, ImVec2(hp0.x + content_w, hp0.y + hdr_h), to_imu32(theme.panel_bg), 8.0f);
        hdl->AddRect(hp0, ImVec2(hp0.x + content_w, hp0.y + hdr_h), to_imu32(theme.border), 8.0f);

        const float back_w = std::round(94.0f * ui_scale);
        const float btn_h = std::max(26.0f, std::round(30.0f * ui_scale));
        const float by = hp0.y + (hdr_h - btn_h) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(hp0.x + 8.0f, by));
        if (ImGui::Button(tr(lang, "< Games##ChBack", "< Jogos##ChBack", "< Juegos##ChBack"), ImVec2(back_w, btn_h))) {
            state.channel_lobby_open = false;
            if (callbacks.on_channel_changed) callbacks.on_channel_changed("");
        }

        const float th_h = hdr_h - 10.0f;
        const float th_w = std::round(th_h * 1.35f);
        const ImVec2 t0(hp0.x + back_w + 16.0f, hp0.y + 5.0f);
        const ImVec2 t1(t0.x + th_w, t0.y + th_h);
        if (SDL_Texture* tex = atlas.thumbnail(ch_game_stem)) {
            hdl->AddImageRounded(reinterpret_cast<ImTextureID>(tex), t0, t1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), 4.0f);
        } else {
            hdl->AddRectFilled(t0, t1, to_imu32(theme.card_bg), 4.0f);
        }

        const float bw_host = std::round(108.0f * ui_scale);
        const float bw_off  = std::round(120.0f * ui_scale);
        const float bw_sr   = std::round(96.0f * ui_scale);
        const float bw_rank = std::round(94.0f * ui_scale);
        const float bgap = std::round(6.0f * ui_scale);
        const float btns_total = bw_host + bw_off + bw_sr + bw_rank + bgap * 3.0f;

        hdl->PushClipRect(ImVec2(t1.x + 10.0f, hp0.y + 4.0f), ImVec2(std::max(t1.x + 60.0f, hp0.x + content_w - btns_total - 20.0f), hp0.y + hdr_h - 4.0f), true);
        hdl->AddText(ImVec2(t1.x + 10.0f, hp0.y + (hdr_h - ImGui::GetTextLineHeight()) * 0.5f), to_imu32(theme.accent), ch_game_stem.c_str());
        hdl->PopClipRect();

        float bx = hp0.x + content_w - btns_total - 10.0f;
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
        if (ImGui::Button(tr(lang, "Host Room##ChHdrHost", "Criar Sala##ChHdrHost", "Crear Sala##ChHdrHost"), ImVec2(bw_host, btn_h))) {
            state.host_draft.game_name = state.channel_lobby_game;
            state.host_draft.rom_path = state.channel_lobby_rom_path;
            state.host_draft.delay_frames = state.profile.default_delay;
            state.active_modal = ModalType::HostMatch;
        }
        ImGui::PopStyleColor(2);
        bx += bw_host + bgap;
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        if (ImGui::Button(tr(lang, "Play Offline##ChHdrOff", "Jogar Offline##ChHdrOff", "Jugar Offline##ChHdrOff"), ImVec2(bw_off, btn_h))) {
            if (callbacks.on_launch_rom_offline) {
                callbacks.on_launch_rom_offline(state.channel_lobby_rom_path, state.channel_lobby_game, false);
            }
        }
        bx += bw_off + bgap;
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        if (ImGui::Button(tr(lang, "Speedrun##ChHdrSr", "Speedrun##ChHdrSr", "Speedrun##ChHdrSr"), ImVec2(bw_sr, btn_h))) {
            if (callbacks.on_launch_rom_offline) {
                callbacks.on_launch_rom_offline(state.channel_lobby_rom_path, state.channel_lobby_game, true);
            }
        }
        bx += bw_sr + bgap;
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        if (ImGui::Button(tr(lang, "Rankings##ChHdrRank", "Ranking##ChHdrRank", "Ranking##ChHdrRank"), ImVec2(bw_rank, btn_h))) {
            std::snprintf(state.speedrun_game_filter, sizeof(state.speedrun_game_filter), "%s", ch_game_stem.c_str());
            state.active_tab = MainTab::Speedrun;
        }

        ImGui::SetCursorScreenPos(ImVec2(hp0.x, hp0.y + hdr_h + 6.0f));
    }

    // =========================================================================
    // MAIN CONTENT: CHAT | PLAYING MATCHES | PLAYERS
    // =========================================================================
    const float body_h = ImGui::GetContentRegionAvail().y;
    const float avail_cols_w = std::max(360.0f, content_w - gap * 2.0f);
    float players_w = 400.0f;
    float matches_w = 360.0f;
    float chat_w = 400.0f;
    if (is_widescreen) {
        players_w = 310.0f;
        matches_w = std::clamp(std::floor(content_w * 0.29f), 300.0f, 420.0f);
        chat_w = std::max(240.0f, avail_cols_w - players_w - matches_w);
    } else {
        // 4:3 / smaller resolution: distribute proportionally so PLAYERS is never cut off
        players_w = std::floor(avail_cols_w * 0.29f);
        matches_w = std::floor(avail_cols_w * 0.33f);
        chat_w = std::max(120.0f, avail_cols_w - players_w - matches_w);
    }

    // 1. PER-GAME CHANNEL CHAT
    ImGui::BeginChild("##CenterChat", ImVec2(chat_w, body_h), true);
    {
        const bool in_ch = state.channel_lobby_open && !ch_game_stem.empty();
        auto& active_msgs = in_ch ? state.channel_chats[ch_game_stem] : state.chat_messages;
        char* active_input = in_ch ? state.channel_chat_input : state.chat_input;
        const size_t active_input_sz = in_ch ? sizeof(state.channel_chat_input) : sizeof(state.chat_input);
        bool& active_scroll = in_ch ? state.scroll_channel_chat : state.scroll_chat_to_bottom;

        if (in_ch) {
            char ver_buf[32];
            std::snprintf(ver_buf, sizeof(ver_buf), "r%d", ROLLBACK_CLIENT_BUILD_REV);
            const float vw = ImGui::CalcTextSize(ver_buf).x;
            const float max_title_w = std::max(60.0f, ImGui::GetWindowWidth() - vw - 36.0f);
            const ImVec2 cp0 = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->PushClipRect(cp0, ImVec2(cp0.x + max_title_w, cp0.y + ImGui::GetTextLineHeight() + 4.0f), true);
            ImGui::TextColored(theme.accent, "CHAT - %s", ch_game_stem.c_str());
            ImGui::GetWindowDrawList()->PopClipRect();
            ImGui::SameLine(ImGui::GetWindowWidth() - vw - 14.0f);
            ImGui::TextColored(theme.muted, "%s", ver_buf);
        } else {
            ImGui::TextColored(theme.accent, "%s", tr(lang, "LIVE LOBBY CHAT", "CHAT DO LOBBY", "CHAT DEL LOBBY"));
            ImGui::SameLine();
            ImGui::TextColored(theme.muted, "- %s", state.status_banner.c_str());
            const float after_status_x = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
            char ver_buf[48];
            std::snprintf(ver_buf, sizeof(ver_buf), "v%s (rev %d)", ROLLBACK_CLIENT_APP_VERSION, ROLLBACK_CLIENT_BUILD_REV);
            const float vw = ImGui::CalcTextSize(ver_buf).x;
            const float rx = ImGui::GetWindowWidth() - vw - 12.0f;
            if (rx > after_status_x + 12.0f) {
                ImGui::SameLine(rx);
                ImGui::TextColored(theme.muted, "%s", ver_buf);
            }
        }
        ImGui::Separator();

        const float chat_pad_y = ImGui::GetStyle().FramePadding.y + std::round(6.0f * ui_scale);
        const float chat_input_h = ImGui::GetTextLineHeight() + chat_pad_y * 2.0f;
        const float input_row_h = chat_input_h + ImGui::GetStyle().ItemSpacing.y + 4.0f;
        const float log_h = std::max(60.0f, ImGui::GetContentRegionAvail().y - input_row_h);
        ImGui::BeginChild("##ChatLog", ImVec2(0.0f, log_h), false);
        if (active_msgs.empty() && in_ch) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme.muted);
            ImGui::TextWrapped("%s", tr(lang,
                "Welcome to this game's lobby! Say hi or host a room.",
                "Bem-vindo ao lobby deste jogo! Mande um oi ou crie uma sala.",
                "¡Bienvenido al lobby de este juego! Saluda o crea una sala."));
            ImGui::PopStyleColor();
        }
        for (const auto& msg : active_msgs) {
            ImGui::TextColored(theme.muted, "[%s]", msg.timestamp.c_str());
            ImGui::SameLine();
            if (msg.is_system) {
                ImGui::TextColored(theme.accent, "%s:", msg.sender.c_str());
            } else {
                ImGui::TextColored(theme.green, "%s:", msg.sender.c_str());
            }
            ImGui::SameLine();
            ImGui::TextWrapped("%s", msg.text.c_str());
        }
        if (active_scroll) {
            ImGui::SetScrollHereY(1.0f);
            active_scroll = false;
        }
        ImGui::EndChild();

        const float send_w = std::round(80.0f * ui_scale);
        const float row_y = ImGui::GetCursorPosY();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - send_w - 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, chat_pad_y));
        const bool enter_pressed = ImGui::InputTextWithHint(
            "##ChatInput",
            tr(lang, "Type a message and press Enter...", "Digite uma mensagem e pressione Enter...", "Escribe un mensaje y presiona Enter..."),
            active_input,
            active_input_sz,
            ImGuiInputTextFlags_EnterReturnsTrue
        );
        ImGui::PopStyleVar();
        if (enter_pressed) {
            ImGui::SetKeyboardFocusHere(-1);
        }
        ImGui::SameLine();
        ImGui::SetCursorPosY(row_y);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.5f, 0.42f));
        const bool send_clicked = ImGui::Button(tr(lang, "Send##LobbySend", "Enviar##LobbySend", "Enviar##LobbySend"), ImVec2(send_w, chat_input_h));
        ImGui::PopStyleVar(2);
        if ((enter_pressed || send_clicked) && active_input[0] != '\0') {
            if (in_ch) {
                if (callbacks.on_send_channel_chat) {
                    callbacks.on_send_channel_chat(ch_game_stem, active_input);
                }
            } else if (callbacks.on_send_chat) {
                callbacks.on_send_chat(active_input);
            }
            active_input[0] = '\0';
            active_scroll = true;
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    // 2. OPEN HOSTS & LIVE MATCHES (+ Inferior MATCH ROOM when active)
    ImGui::BeginChild("##LiveMatchesCard", ImVec2(matches_w, body_h), true);
    {
        const float host_pad_y = std::round(4.0f * ui_scale);
        const float host_gap_y = std::round(2.0f * ui_scale);
        const float card_h = std::ceil(ImGui::GetTextLineHeight() * 3.0f + host_gap_y * 2.0f + host_pad_y * 2.0f + 2.0f);
        const float col_avail_y = ImGui::GetContentRegionAvail().y;
        const float min_room_h = std::round(210.0f * ui_scale);
        const float max_top_h = std::max(std::round(88.0f * ui_scale), col_avail_y - min_room_h);
        const float desired_top_h = std::max(
            col_avail_y * 0.45f,
            ImGui::GetTextLineHeightWithSpacing() + card_h * 2.0f + std::round(18.0f * ui_scale)
        );
        const float top_list_h = state.match_room.active
            ? std::min(desired_top_h, max_top_h)
            : 0.0f;

        ImGui::BeginChild("##MatchesTopList", ImVec2(0.0f, top_list_h), false);
        {
            ImGui::TextColored(theme.accent, "%s", tr(lang, "OPEN HOSTS", "SALAS ABERTAS", "SALAS ABIERTAS"));
            ImGui::Separator();
            ImGui::Spacing();

            auto host_matches_ch = [&](const std::string& game_str) -> bool {
                if (!state.channel_lobby_open || ch_game_stem.empty()) return true;
                std::string a = std::filesystem::path(game_str).stem().string();
                std::string b = ch_game_stem;
                for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return a == b;
            };
            bool any_host = false;
            for (const auto& h : state.open_hosts) {
                if (host_matches_ch(h.game)) { any_host = true; break; }
            }
            if (!any_host) {
                ImGui::TextWrapped("%s", tr(lang,
                    "No open hosts for this game yet. Click Host Room above.",
                    "Nenhuma sala aberta para este jogo ainda. Clique em Criar Sala acima.",
                    "No hay salas abiertas para este juego aún. Haz clic en Crear Sala arriba."));
            } else {
                for (const auto& host : state.open_hosts) {
                    if (!host_matches_ch(host.game)) continue;
                    std::string host_country = host.is_self ? state.profile.country : "US";
                    int host_ping = host.is_self ? 0 : -1;
                    for (const auto& p : state.players) {
                        if ((!host.host_id.empty() && p.id == host.host_id) || p.name == host.host_name) {
                            host_country = p.country;
                            host_ping = p.ping_ms;
                            break;
                        }
                    }

                    const float join_w = std::round(78.0f * ui_scale);
                    const float join_h = ImGui::GetFrameHeight();

                    ImGui::PushID(host.host_id.c_str());
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ImGui::GetStyle().WindowPadding.x, host_pad_y));
                    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, host_gap_y));
                    ImGui::BeginChild(
                        "##HostRow",
                        ImVec2(0.0f, card_h),
                        true,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
                    );
                    {
                        const float win_w = ImGui::GetWindowSize().x;
                        const float pad_x = ImGui::GetStyle().WindowPadding.x;
                        const float right_x = win_w - pad_x - join_w;
                        const float flag_w = std::round(20.0f * ui_scale);
                        const float flag_h = std::round(13.0f * ui_scale);

                        // Line 1: Host player name + country flag right after name
                        ImGui::TextColored(theme.text, "%s", host.host_name.c_str());
                        ImGui::SameLine(0.0f, std::round(6.0f * ui_scale));
                        const ImVec2 flag_pos = ImGui::GetCursorScreenPos();
                        const float flag_y_off = (ImGui::GetTextLineHeight() - flag_h) * 0.5f;
                        draw_country_flag(
                            ImGui::GetWindowDrawList(),
                            atlas,
                            ImVec2(flag_pos.x, flag_pos.y + flag_y_off),
                            ImVec2(flag_w, flag_h),
                            host_country,
                            theme
                        );
                        ImGui::Dummy(ImVec2(flag_w, ImGui::GetTextLineHeight()));

                        // Line 2: Emulator & game
                        const std::string stem = std::filesystem::path(host.game).stem().string();
                        ImGui::TextColored(theme.sub, "bsnes | %s", stem.empty() ? host.game.c_str() : stem.c_str());

                        // Line 3: Delay & hoster ping
                        ImGui::TextColored(theme.muted, "%s: %df  |  Ping: %dms",
                            tr(lang, "Delay", "Atraso", "Retraso"), host.delay_frames, host_ping);

                        // Right side: Green Join button (or Waiting) aligned at top-right with Line 1 so it never overlaps Line 2
                        const float pad_y = ImGui::GetStyle().WindowPadding.y;
                        if (host.is_self) {
                            const char* wait_lbl = tr(lang, "Waiting", "Aguardando", "Esperando");
                            const float wait_w = ImGui::CalcTextSize(wait_lbl).x;
                            ImGui::SetCursorPos(ImVec2(
                                win_w - pad_x - wait_w,
                                pad_y
                            ));
                            ImGui::TextColored(theme.sub, "%s", wait_lbl);
                        } else {
                            std::string join_err;
                            const auto* bsnes_cfg = registry.find_by_id("bsnes");
                            bool self_playing = false;
                            for (const auto& sp : state.players) {
                                if (sp.is_self && sp.status == PlayerStatus::Playing) {
                                    self_playing = true;
                                    break;
                                }
                            }
                            const bool self_busy = state.match_room.active || state.is_hosting || self_playing;
                            const bool join_rom_ok = !self_busy && bsnes_cfg && registry.is_rom_compatible(*bsnes_cfg, host.game, &join_err, host.rom_hash);
                            if (self_busy) {
                                join_err = tr(lang,
                                    "Finish your current match or leave your room first.",
                                    "Termine sua partida atual ou saia da sala primeiro.",
                                    "Termina tu partida actual o sal de la sala primero.");
                            } else if (!bsnes_cfg) {
                                join_err = tr(lang,
                                    "bsnes emulator is not configured.",
                                    "Emulador bsnes não configurado.",
                                    "El emulador bsnes no está configurado.");
                            } else if (!join_rom_ok) {
                                join_err = translate_rom_reason(lang, join_err);
                            }

                            ImGui::SetCursorPos(ImVec2(right_x, std::max(2.0f, pad_y - 2.0f)));
                            if (!join_rom_ok) ImGui::BeginDisabled();
                            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                            ImGui::PushStyleColor(ImGuiCol_Button, join_rom_ok ? theme.green : theme.card_bg);
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(
                                std::min(1.0f, theme.green.x + 0.08f),
                                std::min(1.0f, theme.green.y + 0.08f),
                                std::min(1.0f, theme.green.z + 0.08f),
                                1.0f
                            ));
                            ImGui::PushStyleColor(ImGuiCol_Text, join_rom_ok ? IM_COL32(10, 20, 14, 255) : to_imu32(theme.muted));
                            if (ImGui::Button(tr(lang, "Join##HostJoin", "Entrar##HostJoin", "Unirse##HostJoin"), ImVec2(join_w, join_h))) {
                                if (callbacks.on_join_host) callbacks.on_join_host(host);
                            }
                            ImGui::PopStyleColor(3);
                            ImGui::PopStyleVar();
                            if (!join_rom_ok) {
                                ImGui::EndDisabled();
                                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                                    ImGui::SetTooltip("%s", join_err.c_str());
                                }
                            }
                        }
                    }
                    ImGui::EndChild();
                    ImGui::PopStyleVar(2);
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();

        // Inferior part: Active MATCH ROOM
        if (state.match_room.active) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
            ImGui::PushStyleColor(ImGuiCol_Border,
                state.match_room.guest_name.empty() ? theme.accent : theme.green);
            ImGui::BeginChild("##MatchRoomBox", ImVec2(0.0f, 0.0f), true);
            {
                const auto& mr = state.match_room;
                const std::string stem = std::filesystem::path(mr.game).stem().string();
                ImGui::TextColored(theme.accent, "%s", tr(lang, "MATCH ROOM", "SALA DA PARTIDA", "SALA DE PARTIDA"));
                ImGui::SameLine();
                ImGui::TextColored(
                    mr.guest_name.empty() ? theme.sub : theme.green,
                    "- %s",
                    mr.guest_name.empty()
                        ? tr(lang, "Waiting...", "Aguardando...", "Esperando...")
                        : tr(lang, "Ready", "Pronto", "Listo")
                );
                ImGui::Separator();

                ImGui::TextWrapped("%s", stem.c_str());
                ImGui::PushStyleColor(ImGuiCol_Text, theme.sub);
                ImGui::TextWrapped("P1: %s  vs  P2: %s",
                    mr.host_name.c_str(),
                    mr.guest_name.empty() ? tr(lang, "Waiting...", "Aguardando...", "Esperando...") : mr.guest_name.c_str());
                ImGui::PopStyleColor();
                {
                    const float sh = std::round(24.0f * ui_scale);
                    const float text_h = ImGui::GetTextLineHeight();
                    const float y_off = std::max(0.0f, (sh - text_h) * 0.5f);
                    const float base_y = ImGui::GetCursorPosY();
                    if (mr.is_host) {
                        ImGui::SetCursorPosY(base_y + y_off);
                        ImGui::TextColored(theme.sub, "%s:", tr(lang, "Mode", "Modo", "Modo"));
                        ImGui::SameLine(0.0f, std::round(4.0f * ui_scale));
                        ImGui::SetCursorPosY(base_y);
                        const bool is_relay = (mr.mode == "RELAY" || mr.mode == "Relay");
                        const float p2p_w = ImGui::CalcTextSize("P2P").x + std::round(12.0f * ui_scale);
                        const float rly_w = ImGui::CalcTextSize("Relay").x + std::round(12.0f * ui_scale);
                        ImGui::PushID("##RoomModeSel");
                        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
                        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
                        ImGui::PushStyleColor(ImGuiCol_Button, !is_relay ? theme.accent : theme.panel_bg);
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, !is_relay ? theme.accent : theme.hover_bg);
                        ImGui::PushStyleColor(ImGuiCol_Text, !is_relay ? ImVec4(0.06f, 0.08f, 0.10f, 1.0f) : theme.sub);
                        if (ImGui::Button("P2P##rm", ImVec2(p2p_w, sh)) && is_relay) {
                            state.match_room.mode = "P2P";
                            if (callbacks.on_room_mode_changed) callbacks.on_room_mode_changed("P2P");
                        }
                        ImGui::PopStyleColor(3);
                        ImGui::SameLine(0.0f, std::round(3.0f * ui_scale));
                        ImGui::PushStyleColor(ImGuiCol_Button, is_relay ? theme.accent : theme.panel_bg);
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, is_relay ? theme.accent : theme.hover_bg);
                        ImGui::PushStyleColor(ImGuiCol_Text, is_relay ? ImVec4(0.06f, 0.08f, 0.10f, 1.0f) : theme.sub);
                        if (ImGui::Button("Relay##rm", ImVec2(rly_w, sh)) && !is_relay) {
                            state.match_room.mode = "RELAY";
                            if (callbacks.on_room_mode_changed) callbacks.on_room_mode_changed("RELAY");
                        }
                        ImGui::PopStyleColor(3);
                        ImGui::PopStyleVar(2);
                        ImGui::PopID();

                        ImGui::SameLine(0.0f, std::round(6.0f * ui_scale));
                        ImGui::SetCursorPosY(base_y + y_off);
                        ImGui::TextColored(theme.sub, "| %s:", tr(lang, "Delay", "Atraso", "Retraso"));
                    } else {
                        ImGui::SetCursorPosY(base_y + y_off);
                        ImGui::TextColored(theme.sub, "%s: %s | %s:",
                            tr(lang, "Mode", "Modo", "Modo"),
                            mr.mode.c_str(),
                            tr(lang, "Delay", "Atraso", "Retraso"));
                    }
                    ImGui::SameLine(0.0f, std::round(5.0f * ui_scale));
                    const float rem_w = ImGui::GetContentRegionAvail().x;
                    if (mr.is_host) {
                        ImGui::SetCursorPosY(base_y);
                        ImDrawList* rdl = ImGui::GetWindowDrawList();
                        const ImVec2 sp0 = ImGui::GetCursorScreenPos();
                        const float sw = std::clamp(rem_w - 2.0f, std::round(64.0f * ui_scale), std::round(92.0f * ui_scale));
                        const float btn_w = std::floor(sw * 0.28f);
                        rdl->AddRectFilled(sp0, ImVec2(sp0.x + sw, sp0.y + sh), to_imu32(theme.panel_bg), 8.0f);
                        rdl->AddRect(sp0, ImVec2(sp0.x + sw, sp0.y + sh), to_imu32(theme.border), 8.0f);

                        ImGui::PushID("##RoomDelayStep");
                        if (ImGui::InvisibleButton("##dec", ImVec2(btn_w, sh)) && state.match_room.delay_frames > 0) {
                            state.match_room.delay_frames--;
                            const int max_ra = std::clamp(state.match_room.delay_frames, 0, 3);
                            state.match_room.runahead_frames = std::clamp(state.match_room.runahead_frames, 0, max_ra);
                            if (callbacks.on_room_delay_changed) callbacks.on_room_delay_changed(state.match_room.delay_frames);
                        }
                        const bool dec_hov = ImGui::IsItemHovered();
                        if (dec_hov) {
                            rdl->AddRectFilled(sp0, ImVec2(sp0.x + btn_w, sp0.y + sh), to_imu32(theme.hover_bg), 8.0f);
                        }
                        const ImVec2 lts = ImGui::CalcTextSize("<");
                        rdl->AddText(ImVec2(sp0.x + (btn_w - lts.x) * 0.5f, sp0.y + (sh - lts.y) * 0.5f - 1.0f),
                            dec_hov ? to_imu32(theme.text) : to_imu32(theme.sub), "<");

                        char val_buf[16];
                        std::snprintf(val_buf, sizeof(val_buf), "%df", state.match_room.delay_frames);
                        const ImVec2 vts = ImGui::CalcTextSize(val_buf);
                        rdl->AddText(ImVec2(sp0.x + (sw - vts.x) * 0.5f, sp0.y + (sh - vts.y) * 0.5f - 1.0f),
                            to_imu32(theme.text), val_buf);

                        ImGui::SameLine(0.0f, sw - btn_w * 2.0f);
                        if (ImGui::InvisibleButton("##inc", ImVec2(btn_w, sh)) && state.match_room.delay_frames < 7) {
                            state.match_room.delay_frames++;
                            if (callbacks.on_room_delay_changed) callbacks.on_room_delay_changed(state.match_room.delay_frames);
                        }
                        const bool inc_hov = ImGui::IsItemHovered();
                        if (inc_hov) {
                            rdl->AddRectFilled(ImVec2(sp0.x + sw - btn_w, sp0.y), ImVec2(sp0.x + sw, sp0.y + sh), to_imu32(theme.hover_bg), 8.0f);
                        }
                        const ImVec2 rts = ImGui::CalcTextSize(">");
                        rdl->AddText(ImVec2(sp0.x + sw - btn_w + (btn_w - rts.x) * 0.5f, sp0.y + (sh - rts.y) * 0.5f - 1.0f),
                            inc_hov ? to_imu32(theme.text) : to_imu32(theme.sub), ">");
                        ImGui::PopID();
                    } else {
                        ImGui::SetCursorPosY(base_y + y_off);
                        ImGui::TextColored(theme.text, "%df", mr.delay_frames);
                    }

                    // Local Online Run-Ahead stepper (0..min(delay_frames, 3))
                    {
                        const int max_ra = std::clamp(state.match_room.delay_frames, 0, 3);
                        state.match_room.runahead_frames = std::clamp(state.match_room.runahead_frames, 0, max_ra);
                        const float ra_base_y = ImGui::GetCursorPosY() + std::round(2.0f * ui_scale);
                        ImGui::SetCursorPosY(ra_base_y + y_off);
                        ImGui::TextColored(theme.sub, "Run-ahead:");
                        ImGui::SameLine(0.0f, std::round(6.0f * ui_scale));
                        ImGui::SetCursorPosY(ra_base_y);

                        ImDrawList* rdl = ImGui::GetWindowDrawList();
                        const ImVec2 sp0 = ImGui::GetCursorScreenPos();
                        const float sw = std::round(76.0f * ui_scale);
                        const float btn_w = std::floor(sw * 0.28f);
                        if (max_ra == 0) ImGui::BeginDisabled();
                        rdl->AddRectFilled(sp0, ImVec2(sp0.x + sw, sp0.y + sh), to_imu32(theme.panel_bg), 8.0f);
                        rdl->AddRect(sp0, ImVec2(sp0.x + sw, sp0.y + sh), to_imu32(theme.border), 8.0f);

                        ImGui::PushID("##RoomRaStep");
                        if (ImGui::InvisibleButton("##dec", ImVec2(btn_w, sh)) && state.match_room.runahead_frames > 0) {
                            state.match_room.runahead_frames--;
                        }
                        const bool dec_hov = (max_ra > 0) && ImGui::IsItemHovered();
                        if (dec_hov) {
                            rdl->AddRectFilled(sp0, ImVec2(sp0.x + btn_w, sp0.y + sh), to_imu32(theme.hover_bg), 8.0f);
                        }
                        const ImVec2 lts = ImGui::CalcTextSize("<");
                        rdl->AddText(ImVec2(sp0.x + (btn_w - lts.x) * 0.5f, sp0.y + (sh - lts.y) * 0.5f - 1.0f),
                            dec_hov ? to_imu32(theme.text) : to_imu32(theme.sub), "<");

                        char ra_buf[16];
                        std::snprintf(ra_buf, sizeof(ra_buf), "%df", state.match_room.runahead_frames);
                        const ImVec2 vts = ImGui::CalcTextSize(ra_buf);
                        rdl->AddText(ImVec2(sp0.x + (sw - vts.x) * 0.5f, sp0.y + (sh - vts.y) * 0.5f - 1.0f),
                            (max_ra == 0) ? to_imu32(theme.muted) : to_imu32(theme.text), ra_buf);

                        ImGui::SameLine(0.0f, sw - btn_w * 2.0f);
                        if (ImGui::InvisibleButton("##inc", ImVec2(btn_w, sh)) && state.match_room.runahead_frames < max_ra) {
                            state.match_room.runahead_frames++;
                        }
                        const bool inc_hov = (max_ra > 0) && ImGui::IsItemHovered();
                        if (inc_hov) {
                            rdl->AddRectFilled(ImVec2(sp0.x + sw - btn_w, sp0.y), ImVec2(sp0.x + sw, sp0.y + sh), to_imu32(theme.hover_bg), 8.0f);
                        }
                        const ImVec2 rts = ImGui::CalcTextSize(">");
                        rdl->AddText(ImVec2(sp0.x + sw - btn_w + (btn_w - rts.x) * 0.5f, sp0.y + (sh - rts.y) * 0.5f - 1.0f),
                            inc_hov ? to_imu32(theme.text) : to_imu32(theme.sub), ">");
                        ImGui::PopID();
                        if (max_ra == 0) {
                            ImGui::EndDisabled();
                            ImGui::SameLine(0.0f, std::round(6.0f * ui_scale));
                            ImGui::SetCursorPosY(ra_base_y + y_off);
                            ImGui::TextColored(theme.muted, "%s", tr(lang, "(Delay > 0)", "(Atraso > 0)", "(Retraso > 0)"));
                        }
                    }
                }

                const ImGuiStyle& st = ImGui::GetStyle();
                const float input_h = ImGui::GetFrameHeight();
                const float btn_h = input_h;
                const float footer_h = input_h + st.ItemSpacing.y + btn_h + st.ItemSpacing.y + 4.0f;
                const float rlog_h = std::max(std::round(32.0f * ui_scale), ImGui::GetContentRegionAvail().y - footer_h);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
                ImGui::BeginChild("##RoomChatLog", ImVec2(0.0f, rlog_h), true);
                for (const auto& msg : mr.chat_messages) {
                    if (msg.is_system) {
                        ImGui::TextColored(theme.accent, "%s:", msg.sender.c_str());
                    } else {
                        ImGui::TextColored(theme.green, "%s:", msg.sender.c_str());
                    }
                    ImGui::SameLine();
                    ImGui::TextWrapped("%s", msg.text.c_str());
                }
                if (state.match_room.scroll_to_bottom) {
                    ImGui::SetScrollHereY(1.0f);
                    state.match_room.scroll_to_bottom = false;
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                const float avail_w = ImGui::GetContentRegionAvail().x;
                const float send_w = std::round(68.0f * ui_scale);
                const float row_gap = std::round(6.0f * ui_scale);
                ImGui::SetNextItemWidth(std::max(60.0f, avail_w - send_w - row_gap));
                const bool r_enter = ImGui::InputTextWithHint(
                    "##RoomChatInput",
                    tr(lang, "Talk in room...", "Conversar na sala...", "Hablar en la sala..."),
                    state.match_room.chat_input,
                    sizeof(state.match_room.chat_input),
                    ImGuiInputTextFlags_EnterReturnsTrue
                );
                if (r_enter) {
                    ImGui::SetKeyboardFocusHere(-1);
                }
                ImGui::SameLine(0.0f, row_gap);
                const bool r_send = ImGui::Button(tr(lang, "Send##RoomSend", "Enviar##RoomSend", "Enviar##RoomSend"), ImVec2(send_w, input_h));
                if ((r_enter || r_send) && state.match_room.chat_input[0] != '\0') {
                    if (callbacks.on_send_room_chat) {
                        callbacks.on_send_room_chat(state.match_room.chat_input);
                    }
                    state.match_room.chat_input[0] = '\0';
                    state.match_room.scroll_to_bottom = true;
                }

                // Start Match & Leave buttons aligned flush with chat box edges
                const float leave_w = std::round(88.0f * ui_scale);
                const float btn_gap = std::round(8.0f * ui_scale);
                const float start_w = std::max(std::round(80.0f * ui_scale), avail_w - leave_w - btn_gap);
                const bool can_start = mr.is_host && !mr.guest_name.empty();
                if (!can_start) ImGui::BeginDisabled();
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
                if (ImGui::Button(tr(lang, "Start Match##RoomStart", "Iniciar##RoomStart", "Iniciar##RoomStart"), ImVec2(start_w, btn_h))) {
                    if (callbacks.on_start_match_room) callbacks.on_start_match_room();
                }
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar();
                if (!can_start) ImGui::EndDisabled();

                ImGui::SameLine(0.0f, btn_gap);
                ImGui::PushStyleColor(ImGuiCol_Text, theme.red);
                if (ImGui::Button(tr(lang, "Leave##RoomLeave", "Sair##RoomLeave", "Salir##RoomLeave"), ImVec2(leave_w, btn_h))) {
                    if (callbacks.on_leave_match_room) callbacks.on_leave_match_room();
                }
                ImGui::PopStyleColor();
            }
            ImGui::EndChild();
            ImGui::PopStyleColor(2);
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    // 3. RIGHT COLUMN (PLAYERS - scoped to current game channel)
    ImGui::BeginChild("##PlayersColumn", ImVec2(players_w, body_h), true);
    {
        auto in_current_channel = [&](const std::string& ch) -> bool {
            if (!state.channel_lobby_open || ch_game_stem.empty()) return true;
            if (ch.empty()) return false;
            std::string a = ch, b = ch_game_stem;
            for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return a == b;
        };
        auto game_matches_channel = [&](const std::string& game_str) -> bool {
            if (!state.channel_lobby_open || ch_game_stem.empty()) return true;
            std::string a = std::filesystem::path(game_str).stem().string();
            std::string b = ch_game_stem;
            for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return a == b;
        };
        size_t visible_player_count = 0;
        for (const auto& p : state.players) {
            if (p.is_self || in_current_channel(p.channel)) {
                visible_player_count++;
            }
        }
        const float hdr_y = ImGui::GetCursorPosY();
        const float hdr_pad_y = std::round(2.0f * ui_scale);
        const float combo_h = ImGui::GetTextLineHeight() + hdr_pad_y * 2.0f;
        ImGui::SetCursorPosY(hdr_y + std::max(0.0f, (combo_h - ImGui::GetTextLineHeight()) * 0.5f));
        ImGui::TextColored(theme.accent, tr(lang, "PLAYERS (%zu)", "JOGADORES (%zu)", "JUGADORES (%zu)"), visible_player_count);
        {
            bool self_playing = false;
            for (const auto& sp : state.players) {
                if (sp.is_self && sp.status == PlayerStatus::Playing) {
                    self_playing = true;
                    break;
                }
            }
            const bool status_locked = state.match_room.active || state.is_hosting || self_playing;
            const char* lbl_avail = tr(lang, "Available", "Disponível", "Disponible");
            const char* lbl_unavail = tr(lang, "Unavailable", "Indisponível", "No disponible");
            const char* preview = state.profile.available ? lbl_avail : lbl_unavail;
            const float combo_w = std::round(118.0f * ui_scale);
            const float min_x = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + std::round(8.0f * ui_scale);
            const float right_x = std::max(min_x, ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - combo_w);
            ImGui::SameLine(right_x);
            ImGui::SetCursorPosY(hdr_y);
            ImGui::SetNextItemWidth(combo_w);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(6.0f * ui_scale), hdr_pad_y));
            ImGui::PushStyleColor(ImGuiCol_Text, state.profile.available ? theme.green : theme.sub);
            if (status_locked) ImGui::BeginDisabled();
            if (ImGui::BeginCombo("##SelfStatusCombo", preview)) {
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, theme.green);
                if (ImGui::Selectable(lbl_avail, state.profile.available)) {
                    if (!state.profile.available) {
                        state.profile.available = true;
                        if (callbacks.on_status_changed) callbacks.on_status_changed(true);
                    }
                }
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, theme.sub);
                if (ImGui::Selectable(lbl_unavail, !state.profile.available)) {
                    if (state.profile.available) {
                        state.profile.available = false;
                        if (callbacks.on_status_changed) callbacks.on_status_changed(false);
                    }
                }
                ImGui::PopStyleColor();
                ImGui::EndCombo();
                ImGui::PushStyleColor(ImGuiCol_Text, state.profile.available ? theme.green : theme.sub);
            }
            if (status_locked) {
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", tr(lang,
                        "Status is locked while in a match room or game.",
                        "Status bloqueado durante sala de partida ou jogo.",
                        "Estado bloqueado durante sala de partida o juego."));
                }
            }
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }
        ImGui::Separator();

        ImGui::BeginChild("##PlayersScroll", ImVec2(0.0f, 0.0f), false);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 3.0f));
        {
            ImGui::TextColored(theme.green, "%s", tr(lang, "AVAILABLE", "DISPONÍVEL", "DISPONIBLE"));
            for (const auto& p : state.players) {
                if (p.status == PlayerStatus::Available && (p.is_self || in_current_channel(p.channel))) {
                    draw_player_row(state, p, atlas, theme, true, ui_scale);
                }
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            if (atlas.icon_spectators) {
                const float sp_sz = std::round(24.0f * ui_scale);
                ImGui::Image(reinterpret_cast<ImTextureID>(atlas.icon_spectators), ImVec2(sp_sz, sp_sz));
                ImGui::SameLine(0.0f, std::round(6.0f * ui_scale));
            }
            ImGui::TextColored(theme.accent, "%s", tr(lang, "PLAYING", "JOGANDO", "JUGANDO"));
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            for (const auto& match : state.live_matches) {
                if (!game_matches_channel(match.game)) continue;
                ImGui::PushID(match.id.c_str());
                const float mw = ImGui::GetContentRegionAvail().x;
                const float mh = std::max(30.0f, std::round(44.0f * ui_scale));
                const ImVec2 mp0 = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##match_row", ImVec2(mw, mh));
                const bool mhov = ImGui::IsItemHovered();
                const bool mclick = mhov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                if (mclick && callbacks.on_watch_match) {
                    callbacks.on_watch_match(match);
                }
                pdl->AddRectFilled(mp0, ImVec2(mp0.x + mw, mp0.y + mh),
                    mhov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg), 8.0f);
                pdl->AddRect(mp0, ImVec2(mp0.x + mw, mp0.y + mh),
                    mhov ? to_imu32(theme.accent) : to_imu32(theme.border), 8.0f);

                if (ImGui::BeginPopupContextItem("watch_ctx")) {
                    if (ImGui::MenuItem(tr(lang, "WATCH (Spectate)", "ASSISTIR (Espectador)", "VER (Espectador)"))) {
                        if (callbacks.on_watch_match) callbacks.on_watch_match(match);
                    }
                    ImGui::EndPopup();
                }
                if (mhov) {
                    if (match.spectators > 0) {
                        ImGui::SetTooltip(tr(lang,
                            "Double-click to WATCH live match (%d watching)",
                            "Clique duplo para ASSISTIR à partida (%d assistindo)",
                            "Doble clic para VER la partida (%d viendo)"), match.spectators);
                    } else {
                        ImGui::SetTooltip("%s", tr(lang,
                            "Double-click to WATCH live match",
                            "Clique duplo para ASSISTIR à partida",
                            "Doble clic para VER la partida"));
                    }
                }

                char spec_buf[16] = {};
                float count_w = 0.0f;
                if (match.spectators > 0) {
                    std::snprintf(spec_buf, sizeof(spec_buf), "%d", match.spectators);
                    count_w = ImGui::CalcTextSize(spec_buf).x;
                }
                const ImVec2 flag_sz(20.0f, 13.0f);
                const float icon_sz = std::round(22.0f * ui_scale);
                const float watch_area_w = (match.spectators > 0) ? (icon_sz + 16.0f + count_w) : (icon_sz + 14.0f);
                const float content_w = mw - watch_area_w;
                const float vs_w = ImGui::CalcTextSize("vs").x;
                const float vs_cx = mp0.x + content_w * 0.50f;
                const float vs_x = vs_cx - vs_w * 0.5f;

                // Static "vs" at center-left
                pdl->AddText(ImVec2(vs_x, mp0.y + 3.0f), to_imu32(theme.sub), "vs");

                // Player 1: right-aligned against flag (grows leftward, clipped at left margin)
                const float p1_flag_x = vs_x - 6.0f - flag_sz.x;
                draw_country_flag(pdl, atlas, ImVec2(p1_flag_x, mp0.y + 7.0f), flag_sz, match.p1_country, theme);
                const float p1_w = ImGui::CalcTextSize(match.p1_name.c_str()).x;
                const float p1_x = std::max(mp0.x + 10.0f, p1_flag_x - 6.0f - p1_w);
                pdl->PushClipRect(ImVec2(mp0.x + 10.0f, mp0.y + 2.0f), ImVec2(p1_flag_x - 6.0f, mp0.y + 22.0f), true);
                pdl->AddText(ImVec2(p1_x, mp0.y + 3.0f), to_imu32(theme.text), match.p1_name.c_str());
                pdl->PopClipRect();

                // Player 2: flag right after "vs" + name (clipped before Watch icon)
                const float p2_flag_x = vs_x + vs_w + 6.0f;
                draw_country_flag(pdl, atlas, ImVec2(p2_flag_x, mp0.y + 7.0f), flag_sz, match.p2_country, theme);
                const float p2_name_x = p2_flag_x + flag_sz.x + 6.0f;
                pdl->PushClipRect(ImVec2(p2_name_x, mp0.y + 2.0f), ImVec2(mp0.x + mw - watch_area_w - 4.0f, mp0.y + 22.0f), true);
                pdl->AddText(ImVec2(p2_name_x, mp0.y + 3.0f), to_imu32(theme.text), match.p2_name.c_str());
                pdl->PopClipRect();

                // Always show spectator eye icon on the far right; show viewer count next to it when > 0
                if (match.spectators > 0) {
                    const float count_x = mp0.x + mw - 10.0f - count_w;
                    const float count_y = mp0.y + (mh - ImGui::GetTextLineHeight()) * 0.5f;
                    pdl->AddText(ImVec2(count_x, count_y), to_imu32(theme.accent), spec_buf);
                    if (atlas.icon_spectators) {
                        const ImVec2 wp0(count_x - 4.0f - icon_sz, mp0.y + (mh - icon_sz) * 0.5f);
                        pdl->AddImage(
                            reinterpret_cast<ImTextureID>(atlas.icon_spectators),
                            wp0,
                            ImVec2(wp0.x + icon_sz, wp0.y + icon_sz),
                            ImVec2(0.0f, 0.0f),
                            ImVec2(1.0f, 1.0f),
                            mhov ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 255, 255, 225)
                        );
                    }
                } else if (atlas.icon_spectators) {
                    const ImVec2 wp0(mp0.x + mw - 10.0f - icon_sz, mp0.y + (mh - icon_sz) * 0.5f);
                    pdl->AddImage(
                        reinterpret_cast<ImTextureID>(atlas.icon_spectators),
                        wp0,
                        ImVec2(wp0.x + icon_sz, wp0.y + icon_sz),
                        ImVec2(0.0f, 0.0f),
                        ImVec2(1.0f, 1.0f),
                        mhov ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 255, 255, 190)
                    );
                }

                char sub_buf[128];
                std::snprintf(sub_buf, sizeof(sub_buf), "%s | %s",
                    match.emulator.c_str(), match.game.c_str());
                pdl->AddText(ImVec2(mp0.x + 10.0f, mp0.y + 21.0f), to_imu32(theme.sub), sub_buf);
                ImGui::PopID();
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            ImGui::TextColored(theme.sub, "%s", tr(lang, "UNAVAILABLE", "INDISPONÍVEL", "NO DISPONIBLE"));
            for (const auto& p : state.players) {
                if (p.status != PlayerStatus::Available && (p.is_self || in_current_channel(p.channel))) {
                    draw_player_row(state, p, atlas, theme, false, ui_scale);
                }
            }
        }
        ImGui::PopStyleVar();
        ImGui::EndChild();
    }
    ImGui::EndChild();
    } // end Lobby tab else-branch

    if (show_rooms_rail) {
        ImGui::EndGroup();
    }

    // Launch Mode prompt (Offline vs Speedrun) when double-clicking a ROM from Lobby or Channels
    const char* launch_popup_title = tr(lang,
        "How do you want to play?##LaunchModePrompt",
        "Como você quer jogar?##LaunchModePrompt",
        "¿Cómo quieres jugar?##LaunchModePrompt");
    if (state.launch_mode_prompt_open) {
        ImGui::OpenPopup(launch_popup_title);
    }
    if (ImGui::BeginPopupModal(launch_popup_title, &state.launch_mode_prompt_open, ImGuiWindowFlags_AlwaysAutoResize)) {
        const std::string game_stem = std::filesystem::path(state.launch_mode_game_name).stem().string();
        ImGui::TextColored(theme.accent, "%s", game_stem.c_str());
        ImGui::Spacing();
        ImGui::TextColored(theme.muted, "%s", tr(lang,
            "Choose Offline play or Speedrun mode (F8 Reset | F10 Pause | F11 Save).",
            "Escolha Jogar Offline ou modo Speedrun (F8 Zerar | F10 Pausar | F11 Salvar).",
            "Elige Jugar Offline o modo Speedrun (F8 Reiniciar | F10 Pausar | F11 Guardar)."));
        ImGui::Spacing();
        if (ImGui::Button(tr(lang, "Play Offline##LmOff", "Jogar Offline##LmOff", "Jugar Offline##LmOff"), ImVec2(160.0f * ui_scale, 32.0f * ui_scale))) {
            if (callbacks.on_launch_rom_offline) {
                callbacks.on_launch_rom_offline(state.launch_mode_rom_path, state.launch_mode_game_name, false);
            }
            state.launch_mode_prompt_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(theme.green.x * 1.1f, theme.green.y * 1.1f, theme.green.z * 1.1f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.04f, 0.08f, 0.05f, 1.0f));
        if (ImGui::Button(tr(lang, "Start Speedrun##LmSr", "Iniciar Speedrun##LmSr", "Iniciar Speedrun##LmSr"), ImVec2(160.0f * ui_scale, 32.0f * ui_scale))) {
            if (callbacks.on_launch_rom_offline) {
                callbacks.on_launch_rom_offline(state.launch_mode_rom_path, state.launch_mode_game_name, true);
            }
            state.launch_mode_prompt_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor(3);
        ImGui::SameLine();
        if (ImGui::Button(tr(lang, "Cancel##LmCancel", "Cancelar##LmCancel", "Cancelar##LmCancel"), ImVec2(96.0f * ui_scale, 32.0f * ui_scale))) {
            state.launch_mode_prompt_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::End();
}

} // namespace client::ui
