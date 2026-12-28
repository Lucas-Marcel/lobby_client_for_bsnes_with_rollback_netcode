#include "ui/ChannelsView.hpp"
#include "ui/I18n.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace client::ui {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string stem_key(const std::string& name) {
    if (name.empty()) return "";
    return to_lower_ascii(std::filesystem::path(name).stem().string());
}

void open_game_channel(LobbyState& state, const std::string& game, const std::string& rom_path, const LobbyCallbacks& callbacks) {
    const std::string gstem = std::filesystem::path(game).stem().string();
    bool exists = false;
    for (const auto& jc : state.joined_channels) {
        if (to_lower_ascii(jc.stem) == to_lower_ascii(gstem)) {
            exists = true;
            break;
        }
    }
    if (!exists) {
        state.joined_channels.push_back({game, rom_path, gstem});
    }
    state.channel_lobby_game = game;
    state.channel_lobby_rom_path = rom_path;
    state.channel_lobby_open = true;
    state.scroll_channel_chat = true;
    if (callbacks.on_channel_changed) callbacks.on_channel_changed(gstem);
}

std::pair<std::string, std::string> split_title_and_tag(const std::string& stem) {
    const size_t open = stem.find('(');
    if (open == std::string::npos || open == 0) return {stem, ""};
    std::string base = stem.substr(0, open);
    while (!base.empty() && base.back() == ' ') base.pop_back();
    std::string tag = stem.substr(open);
    return {base.empty() ? stem : base, tag};
}

bool contains_ci(const std::string& haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    return to_lower_ascii(haystack).find(to_lower_ascii(needle)) != std::string::npos;
}

struct ChannelStats {
    int channel_players = 0;
    int open_hosts = 0;
    int live_matches = 0;
    int koth_rooms = 0;
    int koth_players = 0;
    int speedrun_count = 0;

    int active_score() const {
        return channel_players * 8 + open_hosts * 12 + live_matches * 20 + koth_rooms * 15 + koth_players * 5;
    }

    int live_people_or_rooms() const {
        return std::max(channel_players, open_hosts + live_matches * 2 + koth_players);
    }

    bool is_active() const {
        return channel_players > 0 || open_hosts > 0 || live_matches > 0 || koth_rooms > 0;
    }
};

bool pill_tab(
    const char* id,
    const char* label,
    bool active,
    const ThemePalette& theme,
    float ui_scale,
    float width
) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float h = std::max(24.0f, std::round(28.0f * ui_scale));
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, h));
    const bool hov = ImGui::IsItemHovered();

    dl->AddRectFilled(
        p0,
        ImVec2(p0.x + width, p0.y + h),
        active ? to_imu32(theme.sel_bg) : (hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)),
        6.0f * ui_scale
    );
    dl->AddRect(
        p0,
        ImVec2(p0.x + width, p0.y + h),
        (active || hov) ? to_imu32(theme.accent) : to_imu32(theme.border),
        6.0f * ui_scale,
        0,
        active ? 1.8f : 1.0f
    );
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(
        ImVec2(p0.x + (width - ts.x) * 0.5f, p0.y + (h - ts.y) * 0.5f - 1.0f),
        active ? to_imu32(theme.accent) : (hov ? to_imu32(theme.text) : to_imu32(theme.sub)),
        label
    );
    return clicked;
}

bool quick_action_btn(
    const char* id,
    const char* label,
    const ImVec4& bg,
    ImU32 fg,
    const ThemePalette& theme,
    float ui_scale,
    float width
) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float h = std::max(26.0f, std::round(30.0f * ui_scale));
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, h));
    const bool hov = ImGui::IsItemHovered();
    const bool act = ImGui::IsItemActive();

    ImVec4 col = bg;
    if (act) {
        col.x *= 0.85f; col.y *= 0.85f; col.z *= 0.85f;
    } else if (hov) {
        col.x = std::min(1.0f, col.x * 1.12f);
        col.y = std::min(1.0f, col.y * 1.12f);
        col.z = std::min(1.0f, col.z * 1.12f);
    }
    dl->AddRectFilled(p0, ImVec2(p0.x + width, p0.y + h), to_imu32(col), 6.0f * ui_scale);
    dl->AddRect(
        p0,
        ImVec2(p0.x + width, p0.y + h),
        hov ? to_imu32(theme.accent) : to_imu32(theme.border),
        6.0f * ui_scale
    );
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(
        ImVec2(p0.x + (width - ts.x) * 0.5f, p0.y + (h - ts.y) * 0.5f - 1.0f),
        fg,
        label
    );
    return clicked;
}

} // namespace

void render_channels_view(
    LobbyState& state,
    const std::vector<ChannelRomItem>& all_roms,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    const LobbyCallbacks& callbacks,
    float ui_scale,
    float gap
) {
    (void)gap;
    const int lang = state.profile.language_idx;
    const float body_h = ImGui::GetContentRegionAvail().y;

    // Aggregate live activity by normalized game stem
    std::unordered_map<std::string, ChannelStats> stats_map;
    for (const auto& p : state.players) {
        if (!p.channel.empty()) {
            stats_map[stem_key(p.channel)].channel_players++;
        }
    }
    for (const auto& h : state.open_hosts) {
        stats_map[stem_key(h.game)].open_hosts++;
    }
    for (const auto& m : state.live_matches) {
        stats_map[stem_key(m.game)].live_matches++;
    }
    for (const auto& k : state.koth_rooms) {
        auto& st = stats_map[stem_key(k.game)];
        st.koth_rooms++;
        st.koth_players += k.count;
    }
    std::unordered_set<std::string> seen_speedrun_ids;
    for (const auto& e : state.speedruns_global) {
        if (!e.id.empty()) seen_speedrun_ids.insert(e.id);
        stats_map[stem_key(e.game)].speedrun_count++;
    }
    for (const auto& e : state.speedruns) {
        if (!e.id.empty() && seen_speedrun_ids.count(e.id) > 0) continue;
        stats_map[stem_key(e.game)].speedrun_count++;
    }

    int total_active_games = 0;
    for (const auto& r : all_roms) {
        auto it = stats_map.find(stem_key(r.title));
        if (it != stats_map.end() && it->second.is_active()) {
            total_active_games++;
        }
    }

    ImGui::BeginChild("##ChannelsPanel", ImVec2(0.0f, body_h), true);
    {
        const float inner_w = ImGui::GetContentRegionAvail().x;
        const float line_h = ImGui::GetTextLineHeight();

        // Header + Search + Filters
        ImGui::TextColored(theme.accent, "%s", tr(lang, "GAME CHANNELS", "CANAIS DE JOGOS", "CANALES DE JUEGOS"));
        ImGui::SameLine();
        ImGui::TextColored(theme.muted, "  (%zu %s | %d %s)",
            all_roms.size(),
            tr(lang, "games", "jogos", "juegos"),
            total_active_games,
            tr(lang, "active now", "ativos agora", "activos ahora"));

        ImGui::Spacing();

        const float f_btn_w = std::round(96.0f * ui_scale);
        const float f_sr_w = std::round(118.0f * ui_scale);
        const float f_gap = std::round(6.0f * ui_scale);
        const bool has_query = (state.channel_search[0] != '\0');
        const float clear_w = has_query ? std::round(28.0f * ui_scale) : 0.0f;
        const float search_w = std::max(140.0f, inner_w - (f_btn_w * 2.0f + f_sr_w + clear_w + f_gap * (has_query ? 4.0f : 3.0f)));

        ImGui::SetNextItemWidth(search_w);
        ImGui::InputTextWithHint(
            "##ChannelSearch",
            tr(lang, "Search game channel...", "Buscar sala do jogo...", "Buscar canal de juego..."),
            state.channel_search,
            sizeof(state.channel_search)
        );
        if (has_query) {
            ImGui::SameLine(0.0f, f_gap);
            if (pill_tab("##ChClearSearch", "X", false, theme, ui_scale, clear_w)) {
                state.channel_search[0] = '\0';
            }
        }
        ImGui::SameLine(0.0f, f_gap);
        if (pill_tab("##ChFilterAll", tr(lang, "All", "Todos", "Todos"), state.channel_filter_mode == 0, theme, ui_scale, f_btn_w)) {
            state.channel_filter_mode = 0;
        }
        ImGui::SameLine(0.0f, f_gap);
        char act_lbl[48];
        std::snprintf(act_lbl, sizeof(act_lbl), "%s (%d)", tr(lang, "Active", "Ativos", "Activos"), total_active_games);
        if (pill_tab("##ChFilterAct", act_lbl, state.channel_filter_mode == 1, theme, ui_scale, f_btn_w)) {
            state.channel_filter_mode = 1;
        }
        ImGui::SameLine(0.0f, f_gap);
        if (pill_tab("##ChFilterSr", tr(lang, "Ranked SR", "Com Ranking", "Con Ranking"), state.channel_filter_mode == 2, theme, ui_scale, f_sr_w)) {
            state.channel_filter_mode = 2;
        }

        ImGui::Spacing();

        // Filter and sort: most active games float to top (Fightcade 2 style)
        struct RankedItem {
            size_t rom_idx = 0;
            ChannelStats stats;
        };
        std::vector<RankedItem> items;
        items.reserve(all_roms.size());
        for (size_t i = 0; i < all_roms.size(); ++i) {
            const auto& r = all_roms[i];
            if (!contains_ci(r.title, state.channel_search)) continue;
            ChannelStats st;
            auto it = stats_map.find(stem_key(r.title));
            if (it != stats_map.end()) st = it->second;
            if (state.channel_filter_mode == 1 && !st.is_active()) continue;
            if (state.channel_filter_mode == 2 && st.speedrun_count == 0) continue;
            items.push_back({i, st});
        }
        std::sort(items.begin(), items.end(), [&](const RankedItem& a, const RankedItem& b) {
            const int sa = a.stats.active_score();
            const int sb = b.stats.active_score();
            if (sa != sb) return sa > sb;
            if (a.stats.speedrun_count != b.stats.speedrun_count) {
                return a.stats.speedrun_count > b.stats.speedrun_count;
            }
            return all_roms[a.rom_idx].title < all_roms[b.rom_idx].title;
        });

        // Reserve space for the bottom action bar when a game is selected
        const bool has_selected = !all_roms.empty() && state.selected_rom_idx >= 0 &&
            state.selected_rom_idx < static_cast<int>(all_roms.size());
        const float bar_h = has_selected ? std::max(std::round(48.0f * ui_scale), line_h + 24.0f) : 0.0f;
        const float grid_h = std::max(100.0f, ImGui::GetContentRegionAvail().y - (has_selected ? bar_h + 8.0f : 0.0f));

        ImGui::BeginChild("##ChannelsGrid", ImVec2(0.0f, grid_h), false);
        if (items.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(theme.muted, "%s",
                state.channel_filter_mode == 1
                    ? tr(lang, "No active rooms right now. Switch to 'All' to open a room for any game!",
                               "Nenhuma sala ativa agora. Mude para 'Todos' para abrir uma sala em qualquer jogo!",
                               "No hay salas activas ahora. ¡Cambia a 'Todos' para abrir una sala en cualquier juego!")
                    : tr(lang, "No games match your filter.",
                               "Nenhum jogo encontrado para esse filtro.",
                               "Ningún juego coincide con tu filtro."));
        } else {
            const float avail_w = ImGui::GetContentRegionAvail().x;
            const float card_gap = std::round(10.0f * ui_scale);
            const float target_card_w = std::round(186.0f * ui_scale);
            const int cols = std::max(2, static_cast<int>((avail_w + card_gap) / (target_card_w + card_gap)));
            const float card_w = std::floor((avail_w - card_gap * (cols - 1)) / static_cast<float>(cols));
            const float thumb_h = std::round(card_w * 0.62f);
            const float footer_h = std::round(line_h * 2.0f + 12.0f);
            const float card_h = thumb_h + footer_h;

            for (size_t idx = 0; idx < items.size(); ++idx) {
                const auto& ri = items[idx];
                const auto& rom = all_roms[ri.rom_idx];
                const std::string gstem = std::filesystem::path(rom.title).stem().string();
                const bool is_sel = (static_cast<int>(ri.rom_idx) == state.selected_rom_idx);

                const int col = static_cast<int>(idx % static_cast<size_t>(cols));
                if (col > 0) ImGui::SameLine(0.0f, card_gap);

                ImGui::PushID(static_cast<int>(10000 + ri.rom_idx));
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                const bool clicked = ImGui::InvisibleButton("##ChCard", ImVec2(card_w, card_h));
                const bool hov = ImGui::IsItemHovered();
                if (hov) {
                    ImGui::BeginTooltip();
                    ImGui::TextColored(theme.accent, "%s", gstem.c_str());
                    if (ri.stats.is_active()) {
                        ImGui::TextColored(theme.green, "%d %s | %d %s | %d KOTH",
                            ri.stats.open_hosts, tr(lang, "open", "abertas", "abiertas"),
                            ri.stats.live_matches, tr(lang, "live", "ao vivo", "en vivo"),
                            ri.stats.koth_rooms);
                    }
                    if (ri.stats.speedrun_count > 0) {
                        ImGui::TextColored(theme.sub, "%d %s",
                            ri.stats.speedrun_count, tr(lang, "speedrun(s)", "tempo(s) SR", "tiempo(s) SR"));
                    }
                    ImGui::TextColored(theme.muted, "%s",
                        tr(lang, "Double-click to enter lobby", "Clique duplo para entrar no lobby", "Doble clic para entrar al lobby"));
                    ImGui::EndTooltip();
                }

                if (clicked) {
                    state.selected_rom_idx = static_cast<int>(ri.rom_idx);
                    state.carousel_offset = static_cast<int>(ri.rom_idx);
                }
                if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    state.selected_rom_idx = static_cast<int>(ri.rom_idx);
                    open_game_channel(state, rom.title, rom.full_path, callbacks);
                }

                // Card background & border
                dl->AddRectFilled(
                    p0,
                    ImVec2(p0.x + card_w, p0.y + card_h),
                    is_sel ? to_imu32(theme.sel_bg) : (hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)),
                    8.0f
                );

                // Thumbnail area
                const ImVec2 t0 = p0;
                const ImVec2 t1(p0.x + card_w, p0.y + thumb_h);
                if (SDL_Texture* tex = atlas.thumbnail(gstem)) {
                    dl->AddImageRounded(
                        reinterpret_cast<ImTextureID>(tex),
                        t0, t1,
                        ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                        IM_COL32(255, 255, 255, 255),
                        8.0f,
                        ImDrawFlags_RoundCornersTop
                    );
                } else {
                    dl->AddRectFilled(t0, t1, to_imu32(theme.panel_bg), 8.0f, ImDrawFlags_RoundCornersTop);
                    const ImVec2 st_ts = ImGui::CalcTextSize("SNES");
                    dl->AddText(
                        ImVec2(t0.x + (card_w - st_ts.x) * 0.5f, t0.y + (thumb_h - st_ts.y) * 0.5f),
                        to_imu32(theme.muted),
                        "SNES"
                    );
                }

                // Always show player count pill (Fightcade 2 style: green when >0, subtle dark when 0)
                float bx = t0.x + 6.0f;
                const float by = t0.y + 6.0f;
                {
                    const int pcount = ri.stats.channel_players > 0
                        ? ri.stats.channel_players
                        : (ri.stats.is_active() ? std::max(1, ri.stats.live_people_or_rooms()) : 0);
                    char badge[24];
                    std::snprintf(badge, sizeof(badge), "%d", pcount);
                    const ImVec2 bts = ImGui::CalcTextSize(badge);
                    const float bw = bts.x + 18.0f;
                    const float bh = line_h + 4.0f;
                    const ImU32 bg_col = (pcount > 0) ? IM_COL32(10, 28, 18, 235) : IM_COL32(12, 14, 18, 195);
                    const ImU32 dot_col = (pcount > 0) ? to_imu32(theme.green) : IM_COL32(120, 130, 145, 190);
                    const ImU32 txt_col = (pcount > 0) ? to_imu32(theme.green) : IM_COL32(190, 198, 210, 210);
                    dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), bg_col, 10.0f);
                    dl->AddCircleFilled(ImVec2(bx + 8.0f, by + bh * 0.5f), 3.2f, dot_col);
                    dl->AddText(ImVec2(bx + 14.0f, by + 2.0f), txt_col, badge);
                    bx += bw + 4.0f;
                }
                if (ri.stats.koth_rooms > 0) {
                    const char* ktag = "KOTH";
                    const ImVec2 bts = ImGui::CalcTextSize(ktag);
                    const float bw = bts.x + 10.0f;
                    const float bh = line_h + 4.0f;
                    dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), IM_COL32(45, 32, 6, 220), 6.0f);
                    dl->AddText(ImVec2(bx + 5.0f, by + 2.0f), IM_COL32(250, 204, 21, 255), ktag);
                    bx += bw + 4.0f;
                }
                if (ri.stats.speedrun_count > 0) {
                    const char* stag = "SR";
                    const ImVec2 bts = ImGui::CalcTextSize(stag);
                    const float bw = bts.x + 10.0f;
                    const float bh = line_h + 4.0f;
                    const float rx = t1.x - bw - 6.0f;
                    if (rx > bx + 4.0f) {
                        dl->AddRectFilled(ImVec2(rx, by), ImVec2(rx + bw, by + bh), IM_COL32(10, 24, 38, 220), 6.0f);
                        dl->AddText(ImVec2(rx + 5.0f, by + 2.0f), to_imu32(theme.accent), stag);
                    }
                }

                // Version/region tag pill on bottom-right of thumbnail (distinguishes duplicate ROMs/hacks!)
                const auto [base_title, ver_tag] = split_title_and_tag(gstem);
                if (!ver_tag.empty()) {
                    const std::string short_tag = (ver_tag.size() > 24) ? (ver_tag.substr(0, 21) + "...") : ver_tag;
                    const ImVec2 tts = ImGui::CalcTextSize(short_tag.c_str());
                    const float tw = std::min(card_w - 12.0f, tts.x + 10.0f);
                    const float th = line_h + 3.0f;
                    const float tx0 = t1.x - tw - 6.0f;
                    const float ty0 = t1.y - th - 5.0f;
                    dl->AddRectFilled(ImVec2(tx0, ty0), ImVec2(tx0 + tw, ty0 + th), IM_COL32(10, 12, 16, 220), 5.0f);
                    dl->PushClipRect(ImVec2(tx0 + 4.0f, ty0), ImVec2(tx0 + tw - 4.0f, ty0 + th), true);
                    dl->AddText(ImVec2(tx0 + 5.0f, ty0 + 1.5f), to_imu32(theme.text), short_tag.c_str());
                    dl->PopClipRect();
                }

                // Footer text: clean base title (truncated cleanly with "...") + activity subtitle
                auto fit_ellipsis = [](const std::string& text, float max_w) -> std::string {
                    if (ImGui::CalcTextSize(text.c_str()).x <= max_w) return text;
                    const float ell_w = ImGui::CalcTextSize("...").x;
                    std::string out = text;
                    while (!out.empty() && ImGui::CalcTextSize(out.c_str()).x + ell_w > max_w) {
                        out.pop_back();
                        while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) {
                            out.pop_back();
                        }
                    }
                    while (!out.empty() && out.back() == ' ') out.pop_back();
                    return out.empty() ? std::string("...") : (out + "...");
                };
                const std::string card_title_fit = fit_ellipsis(base_title, card_w - 16.0f);
                dl->PushClipRect(ImVec2(p0.x + 8.0f, t1.y + 4.0f), ImVec2(p0.x + card_w - 8.0f, p0.y + card_h - 4.0f), true);
                dl->AddText(ImVec2(p0.x + 8.0f, t1.y + 5.0f), is_sel ? to_imu32(theme.accent) : to_imu32(theme.text), card_title_fit.c_str());

                char sub_buf[96];
                if (ri.stats.channel_players > 0) {
                    if (ri.stats.channel_players == 1) {
                        std::snprintf(sub_buf, sizeof(sub_buf), "1 %s",
                            tr(lang, "player in room", "jogador na sala", "jugador en sala"));
                    } else {
                        std::snprintf(sub_buf, sizeof(sub_buf), "%d %s",
                            ri.stats.channel_players,
                            tr(lang, "players in room", "jogadores na sala", "jugadores en sala"));
                    }
                } else if (ri.stats.is_active()) {
                    std::snprintf(sub_buf, sizeof(sub_buf), "%d %s  |  %d %s",
                        ri.stats.open_hosts, tr(lang, "open", "abertas", "abiertas"),
                        ri.stats.live_matches, tr(lang, "live", "ao vivo", "en vivo"));
                } else if (ri.stats.speedrun_count > 0) {
                    std::snprintf(sub_buf, sizeof(sub_buf), "%d %s",
                        ri.stats.speedrun_count, tr(lang, "speedrun(s)", "tempo(s) SR", "tiempo(s) SR"));
                } else {
                    std::snprintf(sub_buf, sizeof(sub_buf), "%s",
                        tr(lang, "Ready to play", "Pronto para jogar", "Listo para jugar"));
                }
                dl->AddText(
                    ImVec2(p0.x + 8.0f, t1.y + 7.0f + line_h),
                    ri.stats.is_active() ? to_imu32(theme.green) : to_imu32(theme.muted),
                    sub_buf
                );
                dl->PopClipRect();

                // Border on top
                dl->AddRect(
                    p0,
                    ImVec2(p0.x + card_w, p0.y + card_h),
                    is_sel ? to_imu32(theme.accent) : (hov ? to_imu32(theme.accent) : (ri.stats.is_active() ? to_imu32(theme.green) : to_imu32(theme.border))),
                    8.0f,
                    0,
                    (is_sel || ri.stats.is_active()) ? 1.8f : 1.0f
                );

                ImGui::PopID();
                if (col == cols - 1) {
                    ImGui::Dummy(ImVec2(0.0f, card_gap * 0.5f));
                }
            }
        }
        ImGui::EndChild();

        // Bottom Selected Game Action Bar
        if (has_selected) {
            const auto& sel_rom = all_roms[state.selected_rom_idx];
            const std::string sel_stem = std::filesystem::path(sel_rom.title).stem().string();
            ImGui::Spacing();
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            const ImVec2 bp0 = ImGui::GetCursorScreenPos();
            bdl->AddRectFilled(bp0, ImVec2(bp0.x + inner_w, bp0.y + bar_h), to_imu32(theme.panel_bg), 8.0f);
            bdl->AddRect(bp0, ImVec2(bp0.x + inner_w, bp0.y + bar_h), to_imu32(theme.border), 8.0f);

            const float bw_enter = std::round(138.0f * ui_scale);
            const float bw_off   = std::round(124.0f * ui_scale);
            const float bgap = std::round(8.0f * ui_scale);
            const float total_btns_w = bw_enter + bw_off + bgap;

            bdl->PushClipRect(ImVec2(bp0.x + 10.0f, bp0.y + 4.0f), ImVec2(std::max(bp0.x + 60.0f, bp0.x + inner_w - total_btns_w - 20.0f), bp0.y + bar_h - 4.0f), true);
            bdl->AddText(ImVec2(bp0.x + 12.0f, bp0.y + (bar_h - line_h) * 0.5f), to_imu32(theme.accent), sel_stem.c_str());
            bdl->PopClipRect();

            const float btn_y = bp0.y + (bar_h - std::max(26.0f, std::round(30.0f * ui_scale))) * 0.5f;
            float bx = bp0.x + inner_w - total_btns_w - 10.0f;

            ImGui::SetCursorScreenPos(ImVec2(bx, btn_y));
            if (quick_action_btn("##ChEnterBtn", tr(lang, "Enter Room", "Entrar na Sala", "Entrar a la Sala"), theme.green, IM_COL32(10, 20, 14, 255), theme, ui_scale, bw_enter)) {
                open_game_channel(state, sel_rom.title, sel_rom.full_path, callbacks);
            }
            bx += bw_enter + bgap;

            ImGui::SetCursorScreenPos(ImVec2(bx, btn_y));
            if (quick_action_btn("##ChOffBtn", tr(lang, "Play Offline", "Jogar Offline", "Jugar Offline"), theme.card_bg, to_imu32(theme.text), theme, ui_scale, bw_off)) {
                if (callbacks.on_launch_rom_offline) callbacks.on_launch_rom_offline(sel_rom.full_path, sel_rom.title, false);
            }

            ImGui::SetCursorScreenPos(ImVec2(bp0.x, bp0.y + bar_h));
        }
    }
    ImGui::EndChild();
}

} // namespace client::ui
