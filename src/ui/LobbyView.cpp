#include "ui/LobbyView.hpp"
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
                state.active_modal = ModalType::ChallengePlayer;
            }
            if (ImGui::BeginPopupContextItem("player_ctx")) {
                if (ImGui::MenuItem(tr(lang, "Challenge Player", "Desafiar Jogador", "Desafiar Jugador"))) {
                    state.challenge_draft.target_player_id = player.id;
                    state.challenge_draft.target_player_name = player.name;
                    state.challenge_draft.mode_idx = 0;
                    state.active_modal = ModalType::ChallengePlayer;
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
    const float icon_btn_gap = std::round(8.0f * ui_scale);
    const float icons_row_w = 4.0f * icon_btn_w + 3.0f * icon_btn_gap;
    const float icons_block_w = icons_row_w + std::round(16.0f * ui_scale);
    const float host_col_w = std::round(156.0f * ui_scale);
    const float arrow_w = std::round(28.0f * ui_scale);
    const float avail_strip = std::max(140.0f, total_w - std::round(28.0f * ui_scale) - icons_block_w - host_col_w - arrow_w * 2.0f - std::round(20.0f * ui_scale));
    const float card_w = std::floor((avail_strip - (kTargetCards - 1) * 6.0f) / static_cast<float>(kTargetCards));
    const float thumb_w = std::max(40.0f, card_w - 8.0f);
    const float thumb_h = std::floor(thumb_w * 0.75f); // Exact 4:3 SNES aspect ratio
    const float row_h = thumb_h + std::round(56.0f * ui_scale); // Room for 2 lines of ROM title + descenders
    const float top_bar_h = std::max(std::round(204.0f * ui_scale), row_h + std::round(24.0f * ui_scale));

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
        ImGui::SetCursorPos(ImVec2(std::round(12.0f * ui_scale), std::round(6.0f * ui_scale)));
        ImGui::BeginGroup();
        {
            if (atlas.logo_bsnes && atlas.logo_bsnes_w > 0 && atlas.logo_bsnes_h > 0) {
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
                state.active_modal = ModalType::ControllerConfig;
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
        ImGui::EndGroup();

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
                        if (state.rompack_configured) {
                            ImGui::Spacing();
                            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                            ImGui::PushStyleColor(ImGuiCol_Button, theme.accent);
                            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 16, 24, 255));
                            if (ImGui::Button(tr(lang, "Download ROM Pack##EmptySync", "Baixar Pacote de ROMs##EmptySync", "Descargar Pack de ROMs##EmptySync"), ImVec2(std::round(180.0f * ui_scale), std::round(30.0f * ui_scale)))) {
                                if (callbacks.on_sync_rompack) callbacks.on_sync_rompack();
                            }
                            ImGui::PopStyleColor(2);
                            ImGui::PopStyleVar();
                        }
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
                        if (callbacks.on_launch_rom_offline) {
                            callbacks.on_launch_rom_offline(item.full_path, item.title);
                        }
                    }
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                        state.selected_rom_idx = idx;
                    }
                    if (ImGui::BeginPopupContextItem("rom_ctx")) {
                        if (ImGui::MenuItem(tr(lang, "Play Offline", "Jogar Offline", "Jugar Offline"))) {
                            if (callbacks.on_launch_rom_offline) {
                                callbacks.on_launch_rom_offline(item.full_path, item.title);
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
                            "%s\nDouble-click: Play Offline | Right-click: Options",
                            "%s\nClique duplo: Jogar Offline | Botão direito: Opções",
                            "%s\nDoble clic: Jugar Offline | Clic derecho: Opciones"), item.title.c_str());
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
                const float host_x = ImGui::GetCursorPosX();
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

                    if (state.rompack_configured) {
                        const float sync_h = std::round(24.0f * ui_scale);
                        ImGui::SetCursorPos(ImVec2(host_x, host_y + host_btn_h + std::round(6.0f * ui_scale)));
                        const ImVec2 sp0 = ImGui::GetCursorScreenPos();
                        if (state.rompack_busy) ImGui::BeginDisabled();
                        const bool sclick = ImGui::InvisibleButton("##SyncRomBtn", ImVec2(hsz.x, sync_h));
                        const bool shov = ImGui::IsItemHovered();
                        if (state.rompack_busy) ImGui::EndDisabled();

                        dl->AddRectFilled(sp0, ImVec2(sp0.x + hsz.x, sp0.y + sync_h),
                            shov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg), 6.0f);
                        dl->AddRect(sp0, ImVec2(sp0.x + hsz.x, sp0.y + sync_h),
                            shov ? to_imu32(theme.accent) : to_imu32(theme.border), 6.0f);
                        const char* slabel = state.rompack_busy
                            ? tr(lang, "Syncing...", "Sincronizando...", "Sincronizando...")
                            : tr(lang, "Sync ROMs", "Sincronizar ROMs", "Sincronizar ROMs");
                        const float sfsz = std::max(11.0f, std::round(ImGui::GetFontSize() * 0.88f));
                        const ImVec2 sts = ImGui::GetFont()->CalcTextSizeA(sfsz, 10000.0f, 0.0f, slabel);
                        dl->AddText(ImGui::GetFont(), sfsz,
                            ImVec2(sp0.x + (hsz.x - sts.x) * 0.5f, sp0.y + (sync_h - sts.y) * 0.5f - 0.5f),
                            state.rompack_busy ? to_imu32(theme.muted) : to_imu32(theme.accent), slabel);

                        const char* cap1 = tr(lang, "Download more ROMs", "Baixar mais ROMs", "Descargar más ROMs");
                        const char* cap2 = tr(lang, "if available", "se disponível", "si hay disponibles");
                        const float cfsz = std::max(9.0f, std::round(ImGui::GetFontSize() * 0.72f));
                        const ImVec2 cts1 = ImGui::GetFont()->CalcTextSizeA(cfsz, 10000.0f, 0.0f, cap1);
                        const ImVec2 cts2 = ImGui::GetFont()->CalcTextSizeA(cfsz, 10000.0f, 0.0f, cap2);
                        const float cap_y = sp0.y + sync_h + std::round(2.0f * ui_scale);
                        dl->AddText(ImGui::GetFont(), cfsz,
                            ImVec2(sp0.x + (hsz.x - cts1.x) * 0.5f, cap_y),
                            to_imu32(theme.muted), cap1);
                        dl->AddText(ImGui::GetFont(), cfsz,
                            ImVec2(sp0.x + (hsz.x - cts2.x) * 0.5f, cap_y + cts1.y + 1.0f),
                            to_imu32(theme.muted), cap2);

                        if (sclick && !state.rompack_busy && callbacks.on_sync_rompack) {
                            callbacks.on_sync_rompack();
                        }
                    }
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
                lhov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg), 6.0f * ui_scale);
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
        const float tab_w = std::round(132.0f * ui_scale);
        const float tab_gap = std::round(6.0f * ui_scale);

        auto draw_tab_pill = [&](const char* id, const char* label, MainTab tab) {
            const bool active = (state.active_tab == tab);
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
            const ImVec2 ts = ImGui::CalcTextSize(label);
            tdl->AddText(
                ImVec2(p0.x + (tab_w - ts.x) * 0.5f, p0.y + (tab_h - ts.y) * 0.5f - 1.0f),
                active ? to_imu32(theme.accent) : (hov ? to_imu32(theme.text) : to_imu32(theme.sub)),
                label
            );
        };

        draw_tab_pill("##MainTabLobby", tr(lang, "Lobby", "Lobby", "Lobby"), MainTab::Lobby);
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
            std::snprintf(koth_label, sizeof(koth_label), "KOTH (%zu)", state.koth_rooms.size());
        } else {
            std::snprintf(koth_label, sizeof(koth_label), "KOTH");
        }
        draw_tab_pill("##MainTabKoth", koth_label, MainTab::Koth);

        if (state.active_tab == MainTab::Speedrun) {
            ImGui::SameLine(0.0f, std::round(12.0f * ui_scale));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(4.0f * ui_scale));
            ImGui::TextColored(theme.muted, "%s", tr(lang,
                "Local timer & leaderboard (saved to speedruns.json)",
                "Cronômetro e ranking locais (salvos em speedruns.json)",
                "Cronómetro y clasificación locales (guardados en speedruns.json)"));
        } else if (state.active_tab == MainTab::Koth) {
            ImGui::SameLine(0.0f, std::round(12.0f * ui_scale));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(4.0f * ui_scale));
            ImGui::TextColored(theme.muted, "%s", tr(lang,
                "King of the Hill (Winner Stays On queue)",
                "King of the Hill (Rei da Colina / Quem ganha fica)",
                "King of the Hill (El ganador se queda)"));
        } else if (state.speedrun_timer.running) {
            ImGui::SameLine(0.0f, std::round(12.0f * ui_scale));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(4.0f * ui_scale));
            ImGui::TextColored(theme.green, "%s", tr(lang,
                "Speedrun timer is running...",
                "Cronômetro de speedrun em andamento...",
                "El cronómetro de speedrun está corriendo..."));
        }
    }

    ImGui::Dummy(ImVec2(0.0f, 2.0f));

    if (state.active_tab == MainTab::Speedrun) {
        const std::string sr_sel_title = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].title;
        const std::string sr_sel_path = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].full_path;
        render_speedrun_view(state, sr_sel_title, sr_sel_path, atlas, theme, callbacks, ui_scale, gap, is_widescreen);
        ImGui::End();
        return;
    }

    if (state.active_tab == MainTab::Koth) {
        const std::string k_sel_title = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].title;
        const std::string k_sel_path = rom_items.empty() ? std::string{} : rom_items[state.selected_rom_idx].full_path;
        render_koth_view(state, k_sel_title, k_sel_path, atlas, theme, callbacks, ui_scale, gap, is_widescreen);
        ImGui::End();
        return;
    }

    // =========================================================================
    // MAIN CONTENT: CHAT | PLAYING MATCHES | PLAYERS
    // =========================================================================
    const float body_h = ImGui::GetContentRegionAvail().y;
    const float avail_cols_w = std::max(360.0f, total_w - gap * 2.0f);
    float players_w = 400.0f;
    float matches_w = 360.0f;
    float chat_w = 400.0f;
    if (is_widescreen) {
        players_w = 340.0f;
        matches_w = std::clamp(std::floor(total_w * 0.31f), 360.0f, 440.0f);
        chat_w = std::max(260.0f, avail_cols_w - players_w - matches_w);
    } else {
        // 4:3 / smaller resolution: distribute proportionally so PLAYERS is never cut off
        players_w = std::floor(avail_cols_w * 0.29f);
        matches_w = std::floor(avail_cols_w * 0.33f);
        chat_w = std::max(120.0f, avail_cols_w - players_w - matches_w);
    }

    // 1. LIVE LOBBY CHAT
    ImGui::BeginChild("##CenterChat", ImVec2(chat_w, body_h), true);
    {
        ImGui::TextColored(theme.accent, "%s", tr(lang, "LIVE LOBBY CHAT", "CHAT DO LOBBY", "CHAT DEL LOBBY"));
        ImGui::SameLine();
        ImGui::TextColored(theme.muted, "- %s", state.status_banner.c_str());
        const float after_status_x = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
        {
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

        const float send_w = std::round(80.0f * ui_scale);
        const float row_y = ImGui::GetCursorPosY();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - send_w - 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, chat_pad_y));
        const bool enter_pressed = ImGui::InputTextWithHint(
            "##ChatInput",
            tr(lang, "Type a message and press Enter...", "Digite uma mensagem e pressione Enter...", "Escribe un mensaje y presiona Enter..."),
            state.chat_input,
            sizeof(state.chat_input),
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
        if ((enter_pressed || send_clicked) && state.chat_input[0] != '\0') {
            if (callbacks.on_send_chat) {
                callbacks.on_send_chat(state.chat_input);
            }
            state.chat_input[0] = '\0';
            state.scroll_chat_to_bottom = true;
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

            if (state.open_hosts.empty()) {
                ImGui::TextWrapped("%s", tr(lang,
                    "No open hosts yet. Select a ROM above and click Host Match.",
                    "Nenhuma sala aberta. Selecione uma ROM acima e clique em Criar Sala.",
                    "No hay salas abiertas. Selecciona una ROM arriba y haz clic en Crear Sala."));
            } else {
                for (const auto& host : state.open_hosts) {
                    std::string host_country = host.is_self ? state.profile.country : "US";
                    int host_ping = host.is_self ? 0 : 24;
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

    // 3. RIGHT COLUMN (PLAYERS)
    ImGui::BeginChild("##PlayersColumn", ImVec2(players_w, body_h), true);
    {
        const float hdr_y = ImGui::GetCursorPosY();
        const float hdr_pad_y = std::round(2.0f * ui_scale);
        const float combo_h = ImGui::GetTextLineHeight() + hdr_pad_y * 2.0f;
        ImGui::SetCursorPosY(hdr_y + std::max(0.0f, (combo_h - ImGui::GetTextLineHeight()) * 0.5f));
        ImGui::TextColored(theme.accent, tr(lang, "PLAYERS (%zu)", "JOGADORES (%zu)", "JUGADORES (%zu)"), state.players.size());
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
                if (p.status == PlayerStatus::Available) {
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
                if (p.status != PlayerStatus::Available) {
                    draw_player_row(state, p, atlas, theme, false, ui_scale);
                }
            }
        }
        ImGui::PopStyleVar();
        ImGui::EndChild();
    }
    ImGui::EndChild();

    ImGui::End();
}

} // namespace client::ui
