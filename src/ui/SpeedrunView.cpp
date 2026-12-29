#include "ui/SpeedrunView.hpp"
#include "core/SpeedrunStore.hpp"
#include "ui/I18n.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace client::ui {

namespace {

constexpr std::array<const char*, 4> kPresetCategories = {
    "Any%",
    "100%",
    "Warpless",
    "All Stages"
};

std::string to_lower_copy(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool contains_ci(const std::string& haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    return to_lower_copy(haystack).find(to_lower_copy(needle)) != std::string::npos;
}

std::string clean_game_stem(const std::string& title) {
    if (title.empty()) return "";
    return std::filesystem::path(title).stem().string();
}

std::string resolve_active_category(const LobbyState& state) {
    if (state.speedrun_category_idx >= 0 && state.speedrun_category_idx < static_cast<int>(kPresetCategories.size())) {
        return kPresetCategories[state.speedrun_category_idx];
    }
    std::string custom = state.speedrun_custom_category;
    while (!custom.empty() && (custom.front() == ' ' || custom.front() == '\t')) custom.erase(custom.begin());
    while (!custom.empty() && (custom.back() == ' ' || custom.back() == '\t')) custom.pop_back();
    return custom.empty() ? std::string("Custom") : custom;
}

bool action_pill_button(
    const char* id,
    const char* label,
    ImVec2 size,
    const ImVec4& bg_color,
    ImU32 text_color,
    const ThemePalette& theme,
    bool disabled = false,
    float rounding = 7.0f
) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    if (disabled) ImGui::BeginDisabled();
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    if (disabled) ImGui::EndDisabled();

    ImVec4 col = bg_color;
    if (disabled) {
        col = theme.card_bg;
    } else if (active) {
        col.x *= 0.85f;
        col.y *= 0.85f;
        col.z *= 0.85f;
    } else if (hovered) {
        col.x = std::min(1.0f, col.x * 1.12f);
        col.y = std::min(1.0f, col.y * 1.12f);
        col.z = std::min(1.0f, col.z * 1.12f);
    }

    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), to_imu32(col), rounding);
    dl->AddRect(
        p0,
        ImVec2(p0.x + size.x, p0.y + size.y),
        (hovered && !disabled) ? to_imu32(theme.accent) : to_imu32(theme.border),
        rounding
    );

    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(
        ImVec2(p0.x + (size.x - ts.x) * 0.5f, p0.y + (size.y - ts.y) * 0.5f - 1.0f),
        disabled ? to_imu32(theme.muted) : text_color,
        label
    );
    return clicked && !disabled;
}

void record_run(
    LobbyState& state,
    const std::string& game_stem,
    const std::string& category,
    uint64_t time_ms,
    const std::string& notes,
    const LobbyCallbacks& callbacks
) {
    const int lang = state.profile.language_idx;
    if (game_stem.empty()) {
        state.speedrun_feedback = tr(lang,
            "Select a ROM in the top bar first.",
            "Selecione uma ROM na barra superior primeiro.",
            "Selecciona una ROM en la barra superior primero.");
        state.speedrun_feedback_error = true;
        return;
    }
    if (time_ms == 0) {
        state.speedrun_feedback = tr(lang,
            "Run time must be greater than zero.",
            "O tempo precisa ser maior que zero.",
            "El tiempo debe ser mayor que cero.");
        state.speedrun_feedback_error = true;
        return;
    }

    SpeedrunEntry entry;
    entry.id = core::generate_speedrun_id();
    entry.game = game_stem;
    entry.category = category;
    entry.runner = state.profile.nickname.empty() ? std::string("Player") : state.profile.nickname;
    entry.country = state.profile.country.empty() ? std::string("BR") : state.profile.country;
    entry.time_ms = time_ms;
    entry.recorded_at = core::current_timestamp_str();
    entry.notes = notes;

    state.speedruns.push_back(entry);
    if (callbacks.on_save_speedruns) {
        callbacks.on_save_speedruns();
    }
    if (callbacks.on_submit_speedrun) {
        callbacks.on_submit_speedrun(entry);
    }

    state.speedrun_feedback = std::string(tr(lang, "Saved: ", "Salvo: ", "Guardado: "))
        + core::format_run_time_ms(time_ms) + " (" + category + ")";
    state.speedrun_feedback_error = false;
}

} // namespace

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
) {
    const int lang = state.profile.language_idx;
    const float total_w = ImGui::GetContentRegionAvail().x;
    const float body_h = ImGui::GetContentRegionAvail().y;
    const float avail_cols_w = std::max(360.0f, total_w - gap * 2.0f);

    float timer_w = 340.0f;
    float pb_w = 300.0f;
    float board_w = 400.0f;
    if (is_widescreen) {
        timer_w = std::clamp(std::floor(total_w * 0.27f), 320.0f, 380.0f);
        pb_w = std::clamp(std::floor(total_w * 0.24f), 280.0f, 350.0f);
        board_w = std::max(320.0f, avail_cols_w - timer_w - pb_w);
    } else {
        timer_w = std::floor(avail_cols_w * 0.31f);
        pb_w = std::floor(avail_cols_w * 0.26f);
        board_w = std::max(180.0f, avail_cols_w - timer_w - pb_w);
    }

    const std::string active_game_stem = clean_game_stem(selected_rom_title);
    const bool has_selected_rom = !selected_rom_path.empty() && !active_game_stem.empty();

    // Precompute Personal Bests keyed by (game, category) -> best time_ms
    std::map<std::pair<std::string, std::string>, const SpeedrunEntry*> best_by_key;
    std::set<std::string> unique_games;
    for (const auto& entry : state.speedruns) {
        unique_games.insert(entry.game);
        const auto key = std::make_pair(entry.game, entry.category);
        auto it = best_by_key.find(key);
        if (it == best_by_key.end() || entry.time_ms < it->second->time_ms) {
            best_by_key[key] = &entry;
        }
    }

    // =========================================================================
    // 1. LEFT COLUMN: LIVE STOPWATCH, SPLITS & MANUAL ENTRY
    // =========================================================================
    ImGui::BeginChild("##SpeedrunTimerCol", ImVec2(timer_w, body_h), true);
    {
        ImGui::TextColored(theme.accent, "%s", tr(lang, "SPEEDRUN TIMER", "CRONÔMETRO", "CRONÓMETRO"));
        ImGui::SameLine();
        ImGui::TextColored(theme.muted, "%s", tr(lang, "(In-Emu + Online)", "(Emulador + Online)", "(Emulador + Online)"));
        ImGui::Separator();
        ImGui::Spacing();

        // Active ROM info + quick launch
        const float inner_w = ImGui::GetContentRegionAvail().x;
        const float line_h = ImGui::GetTextLineHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 g0 = ImGui::GetCursorScreenPos();
        const float gh = std::max(std::round(54.0f * ui_scale), std::round(line_h * 2.0f + 18.0f));
        dl->AddRectFilled(g0, ImVec2(g0.x + inner_w, g0.y + gh), to_imu32(theme.card_bg), 7.0f);
        dl->AddRect(g0, ImVec2(g0.x + inner_w, g0.y + gh), to_imu32(theme.border), 7.0f);

        const float th_h = gh - 12.0f;
        const float th_w = std::round(th_h * (4.0f / 3.0f));
        const ImVec2 th0(g0.x + 6.0f, g0.y + 6.0f);
        const ImVec2 th1(th0.x + th_w, th0.y + th_h);
        if (has_selected_rom) {
            if (SDL_Texture* tex = atlas.thumbnail(active_game_stem)) {
                dl->AddImage(reinterpret_cast<ImTextureID>(tex), th0, th1);
            } else {
                dl->AddRectFilled(th0, th1, to_imu32(theme.panel_bg), 4.0f);
                dl->AddText(ImVec2(th0.x + 4.0f, th0.y + 4.0f), to_imu32(theme.sub), "SNES");
            }
        } else {
            dl->AddRectFilled(th0, th1, to_imu32(theme.panel_bg), 4.0f);
        }
        dl->AddRect(th0, th1, to_imu32(theme.border), 3.0f);

        const float tx = th1.x + 8.0f;
        dl->PushClipRect(ImVec2(tx, g0.y + 4.0f), ImVec2(g0.x + inner_w - 6.0f, g0.y + gh - 4.0f), true);
        dl->AddText(ImVec2(tx, g0.y + 7.0f), to_imu32(theme.muted),
            tr(lang, "SELECTED GAME", "JOGO SELECIONADO", "JUEGO SELECCIONADO"));
        dl->AddText(ImVec2(tx, g0.y + 9.0f + line_h),
            has_selected_rom ? to_imu32(theme.text) : to_imu32(theme.muted),
            has_selected_rom ? active_game_stem.c_str() : tr(lang, "Pick a ROM above", "Escolha uma ROM acima", "Elige una ROM arriba"));
        dl->PopClipRect();

        ImGui::Dummy(ImVec2(inner_w, gh));

        if (action_pill_button(
                "##LaunchSpeedrunRom",
                tr(lang, "Play Selected ROM (Offline)", "Jogar ROM Selecionada (Offline)", "Jugar ROM Seleccionada (Offline)"),
                ImVec2(inner_w, std::round(28.0f * ui_scale)),
                theme.panel_bg,
                to_imu32(theme.accent),
                theme,
                !has_selected_rom)) {
            if (callbacks.on_launch_rom_offline) {
                callbacks.on_launch_rom_offline(selected_rom_path, selected_rom_title, state.speedrun_auto_start);
            }
        }

        ImGui::Checkbox(
            tr(lang,
               "Auto-start timer on launch",
               "Auto-iniciar ao abrir a ROM",
               "Auto-iniciar al abrir la ROM"),
            &state.speedrun_auto_start
        );
        ImGui::PushStyleColor(ImGuiCol_Text, theme.muted);
        ImGui::TextWrapped(
            "%s",
            tr(lang,
               "In-emu timer (Frame 1): F8 Reset | F10 Pause | F11 Save",
               "Timer no emulador (Frame 1): F8 Zerar | F10 Pausar | F11 Salvar",
               "Timer en emulador (Frame 1): F8 Reiniciar | F10 Pausar | F11 Guardar")
        );
        ImGui::PopStyleColor();

        ImGui::Spacing();

        // Category selector
        ImGui::TextColored(theme.sub, "%s", tr(lang, "Category", "Categoria", "Categoría"));
        const char* cat_items[] = {
            "Any%",
            "100%",
            "Warpless",
            "All Stages",
            tr(lang, "Custom...", "Personalizada...", "Personalizada...")
        };
        ImGui::SetNextItemWidth(inner_w);
        ImGui::Combo("##SrCategoryCombo", &state.speedrun_category_idx, cat_items, IM_ARRAYSIZE(cat_items));
        if (state.speedrun_category_idx == 4) {
            ImGui::SetNextItemWidth(inner_w);
            ImGui::InputTextWithHint(
                "##SrCustomCat",
                tr(lang, "e.g. Low%, Pacifist...", "ex.: Low%, Sem Dano...", "ej.: Low%, Sin Daño..."),
                state.speedrun_custom_category,
                sizeof(state.speedrun_custom_category)
            );
        }

        ImGui::Spacing();

        // Big stopwatch display
        const uint64_t elapsed_ms = state.speedrun_timer.elapsed_ms();
        const std::string time_str = core::format_run_time_ms(elapsed_ms);
        const ImVec2 tbox0 = ImGui::GetCursorScreenPos();
        const float tbox_h = std::round(52.0f * ui_scale);
        dl->AddRectFilled(tbox0, ImVec2(tbox0.x + inner_w, tbox0.y + tbox_h), to_imu32(theme.bar_bg), 8.0f);
        dl->AddRect(
            tbox0,
            ImVec2(tbox0.x + inner_w, tbox0.y + tbox_h),
            state.speedrun_timer.running ? to_imu32(theme.green) : to_imu32(theme.border),
            8.0f,
            0,
            state.speedrun_timer.running ? 2.0f : 1.0f
        );

        const float big_font_sz = std::max(22.0f, std::round(ImGui::GetFontSize() * 1.9f));
        const ImVec2 big_ts = ImGui::GetFont()->CalcTextSizeA(big_font_sz, 10000.0f, 0.0f, time_str.c_str());
        const ImU32 time_col = state.speedrun_timer.running
            ? to_imu32(theme.green)
            : (elapsed_ms > 0 ? to_imu32(theme.accent) : to_imu32(theme.text));
        dl->AddText(
            ImGui::GetFont(),
            big_font_sz,
            ImVec2(tbox0.x + (inner_w - big_ts.x) * 0.5f, tbox0.y + (tbox_h - big_ts.y) * 0.5f),
            time_col,
            time_str.c_str()
        );
        ImGui::Dummy(ImVec2(inner_w, tbox_h));

        ImGui::Spacing();

        // Timer buttons row
        const float btn_gap = 6.0f;
        const float half_w = (inner_w - btn_gap) * 0.5f;
        const float btn_h = std::round(28.0f * ui_scale);

        if (state.speedrun_timer.running) {
            if (action_pill_button("##SrPause", tr(lang, "Pause", "Pausar", "Pausar"), ImVec2(half_w, btn_h), theme.red, IM_COL32(255, 255, 255, 255), theme)) {
                state.speedrun_timer.pause();
            }
        } else {
            if (action_pill_button("##SrStart", tr(lang, "Start", "Iniciar", "Iniciar"), ImVec2(half_w, btn_h), theme.green, IM_COL32(10, 20, 14, 255), theme)) {
                state.speedrun_timer.start();
            }
        }
        ImGui::SameLine(0.0f, btn_gap);
        if (action_pill_button("##SrSplit", tr(lang, "Split", "Parcial", "Parcial"), ImVec2(half_w, btn_h), theme.card_bg, to_imu32(theme.text), theme, !state.speedrun_timer.running)) {
            state.speedrun_timer.split();
        }

        if (action_pill_button("##SrReset", tr(lang, "Reset", "Zerar", "Reiniciar"), ImVec2(half_w, btn_h), theme.card_bg, to_imu32(theme.sub), theme, elapsed_ms == 0 && state.speedrun_timer.splits_ms.empty())) {
            state.speedrun_timer.reset();
        }
        ImGui::SameLine(0.0f, btn_gap);
        if (action_pill_button("##SrSaveRun", tr(lang, "Save Run", "Salvar Tempo", "Guardar Tiempo"), ImVec2(half_w, btn_h), theme.accent, IM_COL32(10, 16, 24, 255), theme, !has_selected_rom || elapsed_ms == 0)) {
            state.speedrun_timer.pause();
            record_run(
                state,
                active_game_stem,
                resolve_active_category(state),
                state.speedrun_timer.elapsed_ms(),
                state.speedrun_notes,
                callbacks
            );
            state.speedrun_notes[0] = '\0';
        }

        // Optional splits list
        if (!state.speedrun_timer.splits_ms.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(theme.sub, "%s (%zu)", tr(lang, "SPLITS", "PARCIAIS", "PARCIALES"), state.speedrun_timer.splits_ms.size());
            const float splits_h = std::min(110.0f * ui_scale, std::max(54.0f, ImGui::GetContentRegionAvail().y - 140.0f * ui_scale));
            ImGui::BeginChild("##SrSplitsBox", ImVec2(inner_w, splits_h), true);
            uint64_t prev_ms = 0;
            for (size_t i = 0; i < state.speedrun_timer.splits_ms.size(); ++i) {
                const uint64_t sp_ms = state.speedrun_timer.splits_ms[i];
                const uint64_t delta_ms = sp_ms - prev_ms;
                prev_ms = sp_ms;
                ImGui::TextColored(theme.muted, "#%zu", i + 1);
                ImGui::SameLine();
                ImGui::TextColored(theme.text, "%s", core::format_run_time_ms(sp_ms).c_str());
                ImGui::SameLine();
                ImGui::TextColored(theme.accent, "(+%s)", core::format_run_time_ms(delta_ms).c_str());
            }
            ImGui::EndChild();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Manual Entry section
        ImGui::TextColored(theme.accent, "%s", tr(lang, "ADD TIME MANUALLY", "ADICIONAR TEMPO MANUAL", "AÑADIR TIEMPO MANUAL"));
        ImGui::SetNextItemWidth(inner_w);
        ImGui::InputTextWithHint(
            "##SrManualTime",
            tr(lang, "MM:SS.mmm (e.g. 12:34.560)", "MM:SS.mmm (ex.: 12:34.560)", "MM:SS.mmm (ej.: 12:34.560)"),
            state.speedrun_manual_time,
            sizeof(state.speedrun_manual_time)
        );
        ImGui::SetNextItemWidth(inner_w);
        ImGui::InputTextWithHint(
            "##SrNotes",
            tr(lang, "Notes (optional)...", "Notas (opcional)...", "Notas (opcional)..."),
            state.speedrun_notes,
            sizeof(state.speedrun_notes)
        );
        if (action_pill_button(
                "##SrAddManual",
                tr(lang, "Add Record", "Registrar Tempo", "Registrar Tiempo"),
                ImVec2(inner_w, std::round(28.0f * ui_scale)),
                theme.card_bg,
                to_imu32(theme.accent),
                theme,
                !has_selected_rom || state.speedrun_manual_time[0] == '\0')) {
            uint64_t parsed_ms = 0;
            if (core::parse_run_time_ms(state.speedrun_manual_time, parsed_ms)) {
                record_run(
                    state,
                    active_game_stem,
                    resolve_active_category(state),
                    parsed_ms,
                    state.speedrun_notes,
                    callbacks
                );
                state.speedrun_manual_time[0] = '\0';
                state.speedrun_notes[0] = '\0';
            } else {
                state.speedrun_feedback = tr(lang,
                    "Invalid format. Use MM:SS.mmm or HH:MM:SS.mmm.",
                    "Formato inválido. Use MM:SS.mmm ou HH:MM:SS.mmm.",
                    "Formato inválido. Usa MM:SS.mmm o HH:MM:SS.mmm.");
                state.speedrun_feedback_error = true;
            }
        }

        if (!state.speedrun_feedback.empty()) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, state.speedrun_feedback_error ? theme.red : theme.green);
            ImGui::TextWrapped("%s", state.speedrun_feedback.c_str());
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    // =========================================================================
    // 2. CENTER COLUMN: LEADERBOARD TABLE (FILTER BY GAME & CATEGORY)
    // =========================================================================
    ImGui::BeginChild("##SpeedrunBoardCol", ImVec2(board_w, body_h), true);
    {
        const bool is_global = (state.speedrun_board_scope == 1);
        const auto& board_entries = is_global ? state.speedruns_global : state.speedruns;

        ImGui::TextColored(theme.accent, "%s", tr(lang, "SPEEDRUN LEADERBOARD", "RANKING DE SPEEDRUN", "CLASIFICACIÓN DE SPEEDRUN"));
        ImGui::SameLine();
        ImGui::TextColored(theme.muted, "(%zu)", board_entries.size());

        // Local / Global scope toggle + Refresh on the right
        const float scope_btn_w = std::round(64.0f * ui_scale);
        const float refresh_w = std::round(78.0f * ui_scale);
        const float right_group_w = scope_btn_w * 2.0f + (is_global ? (refresh_w + 4.0f) : 0.0f) + 12.0f;
        const float cur_right = ImGui::GetWindowContentRegionMax().x - right_group_w;
        if (cur_right > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + 8.0f) {
            ImGui::SameLine(cur_right);
        } else {
            ImGui::SameLine();
        }
        if (is_global) {
            ImGui::PushStyleColor(ImGuiCol_Button, theme.accent);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.05f, 0.08f, 0.12f, 1.0f));
        }
        if (ImGui::SmallButton("Global##SrScope")) {
            state.speedrun_board_scope = 1;
            if (callbacks.on_refresh_speedruns) callbacks.on_refresh_speedruns();
        }
        if (is_global) ImGui::PopStyleColor(2);
        ImGui::SameLine(0.0f, 4.0f);
        if (!is_global) {
            ImGui::PushStyleColor(ImGuiCol_Button, theme.accent);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.05f, 0.08f, 0.12f, 1.0f));
        }
        if (ImGui::SmallButton("Local##SrScope")) {
            state.speedrun_board_scope = 0;
        }
        if (!is_global) ImGui::PopStyleColor(2);
        if (is_global) {
            ImGui::SameLine(0.0f, 4.0f);
            if (ImGui::SmallButton(tr(lang, "Refresh##SrRef", "Atualizar##SrRef", "Actualizar##SrRef"))) {
                if (callbacks.on_refresh_speedruns) callbacks.on_refresh_speedruns();
            }
        }
        ImGui::Separator();

        // Filter row
        const float filter_gap = 6.0f;
        const float all_btn_w = std::round(64.0f * ui_scale);
        const float sel_btn_w = std::round(112.0f * ui_scale);
        const float cat_combo_w = std::round(118.0f * ui_scale);
        const float avail_f_w = ImGui::GetContentRegionAvail().x;
        const float gfilter_w = std::max(90.0f, avail_f_w - all_btn_w - sel_btn_w - cat_combo_w - filter_gap * 3.0f);

        ImGui::SetNextItemWidth(gfilter_w);
        ImGui::InputTextWithHint(
            "##SrGameFilter",
            tr(lang, "Filter game...", "Filtrar jogo...", "Filtrar juego..."),
            state.speedrun_game_filter,
            sizeof(state.speedrun_game_filter)
        );
        ImGui::SameLine(0.0f, filter_gap);
        if (ImGui::Button(tr(lang, "This Game##SrF", "Este Jogo##SrF", "Este Juego##SrF"), ImVec2(sel_btn_w, 0.0f))) {
            if (has_selected_rom) {
                std::snprintf(state.speedrun_game_filter, sizeof(state.speedrun_game_filter), "%s", active_game_stem.c_str());
            }
        }
        ImGui::SameLine(0.0f, filter_gap);
        if (ImGui::Button(tr(lang, "All##SrF", "Todos##SrF", "Todos##SrF"), ImVec2(all_btn_w, 0.0f))) {
            state.speedrun_game_filter[0] = '\0';
            state.speedrun_cat_filter_idx = 0;
        }
        ImGui::SameLine(0.0f, filter_gap);
        const char* cat_filter_items[] = {
            tr(lang, "All Cats", "Todas", "Todas"),
            "Any%",
            "100%",
            "Warpless",
            "All Stages"
        };
        ImGui::SetNextItemWidth(cat_combo_w);
        ImGui::Combo("##SrCatFilter", &state.speedrun_cat_filter_idx, cat_filter_items, IM_ARRAYSIZE(cat_filter_items));

        ImGui::Spacing();

        // Filter & sort entries ascending by time_ms
        std::vector<size_t> filtered_indices;
        filtered_indices.reserve(board_entries.size());
        for (size_t i = 0; i < board_entries.size(); ++i) {
            const auto& e = board_entries[i];
            if (!contains_ci(e.game, state.speedrun_game_filter)) continue;
            if (state.speedrun_cat_filter_idx > 0 && state.speedrun_cat_filter_idx <= static_cast<int>(kPresetCategories.size())) {
                if (e.category != kPresetCategories[state.speedrun_cat_filter_idx - 1]) continue;
            }
            filtered_indices.push_back(i);
        }
        std::sort(filtered_indices.begin(), filtered_indices.end(), [&](size_t a, size_t b) {
            if (board_entries[a].time_ms != board_entries[b].time_ms) {
                return board_entries[a].time_ms < board_entries[b].time_ms;
            }
            return board_entries[a].recorded_at < board_entries[b].recorded_at;
        });

        if (filtered_indices.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(theme.muted, "%s", is_global
                ? tr(lang,
                    "No online speedrun records yet.\nConnect to the lobby and save a run to appear here!",
                    "Nenhum recorde online ainda.\nConecte-se ao lobby e salve um tempo para aparecer aqui!",
                    "Aún no hay récords en línea.\n¡Conéctate al lobby y guarda un tiempo para aparecer aquí!")
                : tr(lang,
                    "No speedrun times recorded yet.\nStart the timer or add a manual time on the left!",
                    "Nenhum tempo registrado ainda.\nInicie o cronômetro ou adicione um tempo manual à esquerda!",
                    "Aún no hay tiempos registrados.\n¡Inicia el cronómetro o añade un tiempo manual a la izquierda!"));
        } else {
            constexpr ImGuiTableFlags tbl_flags =
                ImGuiTableFlags_RowBg |
                ImGuiTableFlags_BordersInnerH |
                ImGuiTableFlags_ScrollY |
                ImGuiTableFlags_SizingStretchProp;

            const int col_count = is_global ? 5 : 6;
            ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8.0f, 5.0f));
            if (ImGui::BeginTable("##SpeedrunTable", col_count, tbl_flags, ImVec2(0.0f, ImGui::GetContentRegionAvail().y))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 34.0f * ui_scale);
                ImGui::TableSetupColumn(tr(lang, "Runner", "Jogador", "Jugador"), ImGuiTableColumnFlags_WidthStretch, 1.45f);
                ImGui::TableSetupColumn(tr(lang, "Game", "Jogo", "Juego"), ImGuiTableColumnFlags_WidthStretch, 1.40f);
                ImGui::TableSetupColumn(tr(lang, "Cat.", "Cat.", "Cat."), ImGuiTableColumnFlags_WidthFixed, 78.0f * ui_scale);
                ImGui::TableSetupColumn(tr(lang, "Time", "Tempo", "Tiempo"), ImGuiTableColumnFlags_WidthFixed, 108.0f * ui_scale);
                if (!is_global) {
                    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 30.0f * ui_scale);
                }
                ImGui::TableHeadersRow();

                std::string delete_id;
                for (size_t rank_idx = 0; rank_idx < filtered_indices.size(); ++rank_idx) {
                    const auto& e = board_entries[filtered_indices[rank_idx]];
                    const auto pb_it = best_by_key.find({e.game, e.category});
                    const bool is_pb = (!is_global && pb_it != best_by_key.end() && pb_it->second->id == e.id);

                    ImGui::TableNextRow();
                    ImGui::PushID(e.id.c_str());

                    // Rank
                    ImGui::TableSetColumnIndex(0);
                    ImVec4 rank_col = theme.sub;
                    if (rank_idx == 0) rank_col = ImVec4(0.98f, 0.80f, 0.18f, 1.0f);      // Gold
                    else if (rank_idx == 1) rank_col = ImVec4(0.80f, 0.84f, 0.90f, 1.0f); // Silver
                    else if (rank_idx == 2) rank_col = ImVec4(0.85f, 0.56f, 0.30f, 1.0f); // Bronze
                    ImGui::TextColored(rank_col, "#%zu", rank_idx + 1);

                    // Runner + flag
                    ImGui::TableSetColumnIndex(1);
                    const ImVec2 fp = ImGui::GetCursorScreenPos();
                    draw_country_flag(ImGui::GetWindowDrawList(), atlas, ImVec2(fp.x, fp.y + 2.0f), ImVec2(18.0f, 12.0f), e.country, theme);
                    ImGui::Dummy(ImVec2(22.0f, 12.0f));
                    ImGui::SameLine(0.0f, 2.0f);
                    ImGui::TextUnformatted(e.runner.c_str());

                    // Game
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextUnformatted(e.game.c_str());
                    if (!e.notes.empty() && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s\n%s", e.recorded_at.c_str(), e.notes.c_str());
                    }

                    // Category
                    ImGui::TableSetColumnIndex(3);
                    ImGui::TextColored(theme.sub, "%s", e.category.c_str());

                    // Time + PB indicator
                    ImGui::TableSetColumnIndex(4);
                    ImGui::TextColored(is_pb ? theme.green : theme.text, "%s", core::format_run_time_ms(e.time_ms).c_str());
                    if (is_pb && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", tr(lang, "Personal Best", "Recorde Pessoal", "Récord Personal"));
                    }

                    // Delete button (local only)
                    if (!is_global) {
                        ImGui::TableSetColumnIndex(5);
                        if (ImGui::SmallButton("x")) {
                            delete_id = e.id;
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s", tr(lang, "Delete run", "Excluir tempo", "Eliminar tiempo"));
                        }
                    }

                    ImGui::PopID();
                }

                if (!delete_id.empty()) {
                    state.speedruns.erase(
                        std::remove_if(state.speedruns.begin(), state.speedruns.end(),
                            [&](const SpeedrunEntry& item) { return item.id == delete_id; }),
                        state.speedruns.end()
                    );
                    if (callbacks.on_save_speedruns) {
                        callbacks.on_save_speedruns();
                    }
                }

                ImGui::EndTable();
            }
            ImGui::PopStyleVar();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    // =========================================================================
    // 3. RIGHT COLUMN: PERSONAL BESTS & SUMMARY
    // =========================================================================
    ImGui::BeginChild("##SpeedrunPBCol", ImVec2(pb_w, body_h), true);
    {
        ImGui::TextColored(theme.accent, "%s", tr(lang, "PERSONAL BESTS", "RECORDES PESSOAIS", "RÉCORDS PERSONALES"));
        ImGui::Separator();
        ImGui::Spacing();

        // Compact KPI strip
        const float kpi_gap = 6.0f;
        const float kpi_w = (ImGui::GetContentRegionAvail().x - kpi_gap) * 0.5f;
        const float pb_line_h = ImGui::GetTextLineHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float kpi_h = std::max(std::round(50.0f * ui_scale), std::round(pb_line_h * 2.0f + 16.0f));

        auto draw_kpi = [&](const char* label, const std::string& value, const ImVec4& col) {
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            dl->AddRectFilled(p0, ImVec2(p0.x + kpi_w, p0.y + kpi_h), to_imu32(theme.card_bg), 6.0f);
            dl->AddRect(p0, ImVec2(p0.x + kpi_w, p0.y + kpi_h), to_imu32(theme.border), 6.0f);
            dl->PushClipRect(ImVec2(p0.x + 6.0f, p0.y + 4.0f), ImVec2(p0.x + kpi_w - 6.0f, p0.y + kpi_h - 4.0f), true);
            dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 6.0f), to_imu32(theme.muted), label);
            dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 8.0f + pb_line_h), to_imu32(col), value.c_str());
            dl->PopClipRect();
            ImGui::Dummy(ImVec2(kpi_w, kpi_h));
        };

        draw_kpi(tr(lang, "RUNS", "CORRIDAS", "CARRERAS"), std::to_string(state.speedruns.size()), theme.text);
        ImGui::SameLine(0.0f, kpi_gap);
        draw_kpi(tr(lang, "GAMES", "JOGOS", "JUEGOS"), std::to_string(unique_games.size()), theme.accent);

        ImGui::Spacing();

        // List of PB cards
        ImGui::BeginChild("##SrPBList", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false);
        if (best_by_key.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme.muted);
            ImGui::TextWrapped("%s", tr(lang,
                "Your best time per game and category will appear here.",
                "Seu melhor tempo por jogo e categoria aparecerá aqui.",
                "Tu mejor tiempo por juego y categoría aparecerá aquí."));
            ImGui::PopStyleColor();
        } else {
            for (const auto& [key, entry] : best_by_key) {
                const float card_w = ImGui::GetContentRegionAvail().x;
                const float card_h = std::max(std::round(56.0f * ui_scale), std::round(pb_line_h * 2.0f + 18.0f));
                ImGui::PushID((key.first + "|" + key.second).c_str());
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                const bool clicked = ImGui::InvisibleButton("##PBCard", ImVec2(card_w, card_h));
                const bool hov = ImGui::IsItemHovered();

                ImDrawList* pdl = ImGui::GetWindowDrawList();
                pdl->AddRectFilled(
                    p0,
                    ImVec2(p0.x + card_w, p0.y + card_h),
                    hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg),
                    7.0f
                );
                pdl->AddRect(
                    p0,
                    ImVec2(p0.x + card_w, p0.y + card_h),
                    hov ? to_imu32(theme.accent) : to_imu32(theme.border),
                    7.0f
                );

                const float th_h = card_h - 10.0f;
                const float th_w = std::round(th_h * (4.0f / 3.0f));
                const ImVec2 th0(p0.x + 6.0f, p0.y + 5.0f);
                const ImVec2 th1(th0.x + th_w, th0.y + th_h);
                if (SDL_Texture* tex = atlas.thumbnail(entry->game)) {
                    pdl->AddImage(reinterpret_cast<ImTextureID>(tex), th0, th1);
                } else {
                    pdl->AddRectFilled(th0, th1, to_imu32(theme.panel_bg), 3.0f);
                }
                pdl->AddRect(th0, th1, to_imu32(theme.border), 3.0f);

                const float tx = th1.x + 8.0f;
                const std::string tstr = core::format_run_time_ms(entry->time_ms);
                const ImVec2 tts = ImGui::CalcTextSize(tstr.c_str());
                pdl->AddText(ImVec2(p0.x + card_w - tts.x - 8.0f, p0.y + 6.0f), to_imu32(theme.green), tstr.c_str());

                pdl->PushClipRect(ImVec2(tx, p0.y + 4.0f), ImVec2(std::max(tx + 10.0f, p0.x + card_w - tts.x - 14.0f), p0.y + card_h - 4.0f), true);
                pdl->AddText(ImVec2(tx, p0.y + 7.0f), to_imu32(theme.text), entry->game.c_str());
                pdl->PopClipRect();

                pdl->PushClipRect(ImVec2(tx, p0.y + 4.0f), ImVec2(std::max(tx + 10.0f, p0.x + card_w - 8.0f), p0.y + card_h - 4.0f), true);
                pdl->AddText(ImVec2(tx, p0.y + 9.0f + pb_line_h), to_imu32(theme.sub), entry->category.c_str());
                pdl->PopClipRect();

                if (clicked) {
                    std::snprintf(state.speedrun_game_filter, sizeof(state.speedrun_game_filter), "%s", entry->game.c_str());
                    state.speedrun_cat_filter_idx = 0;
                    for (size_t i = 0; i < kPresetCategories.size(); ++i) {
                        if (entry->category == kPresetCategories[i]) {
                            state.speedrun_cat_filter_idx = static_cast<int>(i + 1);
                            break;
                        }
                    }
                }
                if (hov) {
                    ImGui::SetTooltip("%s", tr(lang,
                        "Click to filter leaderboard",
                        "Clique para filtrar o ranking",
                        "Haz clic para filtrar la clasificación"));
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();

    // 1-click Save Confirmation Modal when bsnes exits after an auto-started run
    const char* popup_title = tr(lang,
        "Save Speedrun?##SrSavePrompt",
        "Salvar Speedrun?##SrSavePrompt",
        "¿Guardar Speedrun?##SrSavePrompt");
    if (state.speedrun_save_prompt_open) {
        ImGui::OpenPopup(popup_title);
    }
    if (ImGui::BeginPopupModal(popup_title, &state.speedrun_save_prompt_open, ImGuiWindowFlags_AlwaysAutoResize)) {
        const std::string cat = resolve_active_category(state);
        const std::string tstr = core::format_run_time_ms(state.speedrun_save_prompt_ms);
        ImGui::TextColored(theme.accent, "%s", state.speedrun_save_prompt_game.c_str());
        ImGui::SameLine();
        ImGui::TextColored(theme.sub, "(%s)", cat.c_str());
        ImGui::Spacing();
        ImGui::Text("%s", tr(lang, "Recorded time:", "Tempo registrado:", "Tiempo registrado:"));
        ImGui::SameLine();
        ImGui::TextColored(theme.green, "%s", tstr.c_str());
        ImGui::Spacing();
        ImGui::TextColored(theme.muted, "%s", tr(lang,
            "Save this run to Local + Global Ranking?",
            "Deseja salvar este tempo no Ranking Local e Global?",
            "¿Guardar este tiempo en el Ranking Local y Global?"));
        ImGui::Spacing();
        if (ImGui::Button(tr(lang, "Save to Ranking##SrPopSave", "Salvar no Ranking##SrPopSave", "Guardar en Ranking##SrPopSave"), ImVec2(170.0f * ui_scale, 0.0f))) {
            record_run(
                state,
                state.speedrun_save_prompt_game,
                cat,
                state.speedrun_save_prompt_ms,
                state.speedrun_notes,
                callbacks
            );
            state.speedrun_notes[0] = '\0';
            state.speedrun_save_prompt_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(tr(lang, "Discard##SrPopDiscard", "Descartar##SrPopDiscard", "Descartar##SrPopDiscard"), ImVec2(110.0f * ui_scale, 0.0f))) {
            state.speedrun_save_prompt_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace client::ui
