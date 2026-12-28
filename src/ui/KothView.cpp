#include "ui/KothView.hpp"
#include "ui/I18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace client::ui {

namespace {

bool koth_button(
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

std::string find_self_id(const LobbyState& state) {
    for (const auto& p : state.players) {
        if (p.is_self) return p.id;
    }
    return "";
}

} // namespace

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
) {
    const int lang = state.profile.language_idx;
    const float total_w = ImGui::GetContentRegionAvail().x;
    const float body_h = ImGui::GetContentRegionAvail().y;
    const std::string self_id = find_self_id(state);
    const std::string sel_stem = selected_rom_title.empty()
        ? std::string{}
        : std::filesystem::path(selected_rom_title).stem().string();
    const bool has_rom = !selected_rom_path.empty() && !selected_rom_title.empty();

    // =========================================================================
    // CASE A: NOT IN A KOTH ROOM -> CREATE ROOM + ACTIVE ROOMS BROWSER
    // =========================================================================
    if (!state.koth_room.active) {
        const float avail_w = std::max(360.0f, total_w - gap);
        const float create_w = is_widescreen
            ? std::clamp(std::floor(total_w * 0.30f), 320.0f, 380.0f)
            : std::floor(avail_w * 0.36f);
        const float list_w = std::max(220.0f, avail_w - create_w);

        // Left: Create KOTH / Crew Battle Room
        const bool is_crew_sel = (state.koth_create_format_idx == 1);
        ImGui::BeginChild("##KothCreateCol", ImVec2(create_w, body_h), true);
        {
            ImGui::TextColored(
                is_crew_sel ? theme.green : theme.accent,
                "%s",
                is_crew_sel
                    ? tr(lang, "CREATE CREW BATTLE", "CRIAR CREW BATTLE", "CREAR CREW BATTLE")
                    : tr(lang, "CREATE KOTH ROOM", "CRIAR SALA KOTH", "CREAR SALA KOTH"));
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextWrapped("%s",
                is_crew_sel
                    ? tr(lang,
                        "Team elimination battle: Team A vs Team B in 1v1 matches. Winners stay in, losers are eliminated (KO) until one team wins!",
                        "Batalha de times por eliminação: Time A vs Time B em lutas 1v1. Quem vence fica, quem perde sai (KO) até restar um time!",
                        "Batalla de equipos por eliminación: Equipo A vs Equipo B en 1v1. Quien gana se queda, quien pierde queda KO hasta que gane un equipo.")
                    : tr(lang,
                        "Classic Online Arcade queue: winner stays King (#1), loser goes to the back of the line while others watch live.",
                        "Fila clássica de fliperama: quem vence fica como Rei (#1), quem perde desce pro fim da fila enquanto os outros assistem ao vivo.",
                        "Cola clásica de arcade: quien gana se queda como Rey (#1), quien pierde baja al final mientras los demás miran en vivo."));
            ImGui::Spacing();

            const float iw = ImGui::GetContentRegionAvail().x;
            ImGui::TextColored(theme.sub, "%s", tr(lang, "Selected ROM", "ROM Selecionada", "ROM Seleccionada"));
            ImGui::TextColored(has_rom ? theme.text : theme.muted, "%s",
                has_rom ? sel_stem.c_str() : tr(lang, "Pick a ROM above", "Escolha uma ROM acima", "Elige una ROM arriba"));
            ImGui::Spacing();

            const char* formats[] = {
                tr(lang, "KOTH (Winner Stays)", "KOTH (Rei da Mesa)", "KOTH (Rey de la Mesa)"),
                tr(lang, "Crew Battle (Team A vs B)", "Crew Battle (Time A vs B)", "Crew Battle (Equipo A vs B)")
            };
            ImGui::TextColored(theme.sub, "%s", tr(lang, "Format", "Formato", "Formato"));
            ImGui::SetNextItemWidth(iw);
            ImGui::Combo("##KothFormat", &state.koth_create_format_idx, formats, IM_ARRAYSIZE(formats));

            ImGui::TextColored(theme.sub, "%s", tr(lang, "Frame Delay", "Delay de Frames", "Delay de Frames"));
            ImGui::SetNextItemWidth(iw);
            ImGui::SliderInt("##KothDelay", &state.koth_create_delay, 0, 7, "%d f");

            const char* modes[] = { "P2P (Direct)", "Relay (Server)" };
            ImGui::TextColored(theme.sub, "%s", tr(lang, "Connection Mode", "Modo de Conexão", "Modo de Conexión"));
            ImGui::SetNextItemWidth(iw);
            ImGui::Combo("##KothMode", &state.koth_create_mode_idx, modes, IM_ARRAYSIZE(modes));

            ImGui::TextColored(theme.sub, "%s", tr(lang, "Max Players", "Máximo de Jogadores", "Máximo de Jugadores"));
            ImGui::SetNextItemWidth(iw);
            ImGui::SliderInt("##KothMaxP", &state.koth_create_max_players, 2, 16);

            ImGui::Spacing();
            const bool can_create = state.connected && has_rom;
            const bool is_crew_create = (state.koth_create_format_idx == 1);
            if (koth_button(
                    "##KothCreateBtn",
                    is_crew_create
                        ? tr(lang, "Open Crew Battle", "Abrir Crew Battle", "Abrir Crew Battle")
                        : tr(lang, "Open KOTH Room", "Abrir Sala KOTH", "Abrir Sala KOTH"),
                    ImVec2(iw, std::round(36.0f * ui_scale)),
                    theme.green,
                    IM_COL32(10, 20, 14, 255),
                    theme,
                    !can_create)) {
                if (callbacks.on_koth_create) {
                    const std::string mode_str = (state.koth_create_mode_idx == 1) ? "RELAY" : "P2P";
                    callbacks.on_koth_create(selected_rom_title, selected_rom_path, state.koth_create_delay, mode_str, state.koth_create_max_players, is_crew_create);
                }
            }
            if (!state.connected) {
                ImGui::Spacing();
                ImGui::TextColored(theme.muted, "%s", tr(lang,
                    "Connect to the lobby server to open or join a KOTH room.",
                    "Conecte ao servidor do lobby para abrir ou entrar em uma sala KOTH.",
                    "Conéctate al servidor del lobby para abrir o unirte a una sala KOTH."));
            }
        }
        ImGui::EndChild();

        ImGui::SameLine(0.0f, gap);

        // Right: Active KOTH / Crew Battle Rooms List
        ImGui::BeginChild("##KothBrowserCol", ImVec2(list_w, body_h), true);
        {
            ImGui::TextColored(theme.accent, "%s (%zu)", tr(lang, "ACTIVE KOTH / CREW ROOMS", "SALAS KOTH / CREW ATIVAS", "SALAS KOTH / CREW ACTIVAS"), state.koth_rooms.size());
            ImGui::Separator();
            ImGui::Spacing();

            if (state.koth_rooms.empty()) {
                ImGui::TextColored(theme.muted, "%s", tr(lang,
                    "No KOTH or Crew Battle rooms open right now.\nCreate one on the left to start playing!",
                    "Nenhuma sala KOTH ou Crew Battle aberta agora.\nCrie uma à esquerda para começar!",
                    "No hay salas KOTH o Crew Battle abiertas ahora.\n¡Crea una a la izquierda para empezar!"));
            } else {
                for (const auto& r : state.koth_rooms) {
                    const float cw = ImGui::GetContentRegionAvail().x;
                    const float ch = std::round(64.0f * ui_scale);
                    ImGui::PushID(r.id.c_str());
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImVec2 p0 = ImGui::GetCursorScreenPos();
                    dl->AddRectFilled(p0, ImVec2(p0.x + cw, p0.y + ch), to_imu32(theme.card_bg), 8.0f);
                    dl->AddRect(p0, ImVec2(p0.x + cw, p0.y + ch), r.in_match ? to_imu32(theme.green) : to_imu32(theme.border), 8.0f);

                    const float th_h = ch - 12.0f;
                    const float th_w = std::round(th_h * (4.0f / 3.0f));
                    const ImVec2 th0(p0.x + 8.0f, p0.y + 6.0f);
                    const ImVec2 th1(th0.x + th_w, th0.y + th_h);
                    const std::string gstem = std::filesystem::path(r.game).stem().string();
                    if (SDL_Texture* tex = atlas.thumbnail(gstem)) {
                        dl->AddImage(reinterpret_cast<ImTextureID>(tex), th0, th1);
                    } else {
                        dl->AddRectFilled(th0, th1, to_imu32(theme.panel_bg), 4.0f);
                    }
                    dl->AddRect(th0, th1, to_imu32(theme.border), 3.0f);

                    const float join_w = std::round(104.0f * ui_scale);
                    const float join_h = std::round(32.0f * ui_scale);
                    const float tx = th1.x + 12.0f;
                    const float right_limit = p0.x + cw - join_w - 18.0f;

                    dl->PushClipRect(ImVec2(tx, p0.y + 4.0f), ImVec2(std::max(tx + 20.0f, right_limit), p0.y + ch - 4.0f), true);
                    std::string title_line = r.crew_mode ? ("[CREW] " + gstem) : gstem;
                    dl->AddText(ImVec2(tx, p0.y + 8.0f), to_imu32(r.crew_mode ? theme.accent : theme.text), title_line.c_str());

                    char info_buf[192];
                    if (r.crew_mode) {
                        std::snprintf(info_buf, sizeof(info_buf), "A %d x %d B  |  %d/%d  |  %s %df",
                            r.team_a_wins, r.team_b_wins,
                            r.count, r.max_players, r.mode.c_str(), r.delay_frames);
                    } else if (r.win_streak > 0 && !r.king_name.empty()) {
                        std::snprintf(info_buf, sizeof(info_buf), "%s: %s (%dW)  |  %d/%d  |  %s %df",
                            tr(lang, "King", "Rei", "Rey"), r.king_name.c_str(), r.win_streak,
                            r.count, r.max_players, r.mode.c_str(), r.delay_frames);
                    } else {
                        std::snprintf(info_buf, sizeof(info_buf), "%s: %s  |  %d/%d  |  %s %df",
                            tr(lang, "Host", "Host", "Host"), r.host_name.c_str(),
                            r.count, r.max_players, r.mode.c_str(), r.delay_frames);
                    }
                    dl->AddText(ImVec2(tx, p0.y + 30.0f), to_imu32(theme.sub), info_buf);
                    dl->PopClipRect();

                    ImGui::SetCursorScreenPos(ImVec2(p0.x + cw - join_w - 10.0f, p0.y + (ch - join_h) * 0.5f));
                    const bool full = (r.count >= r.max_players);
                    if (koth_button(
                            "##KothJoinBtn",
                            full ? tr(lang, "Full", "Cheia", "Llena")
                                 : (r.crew_mode ? tr(lang, "Join Crew", "Entrar Time", "Entrar Equipo")
                                                : tr(lang, "Join Queue", "Entrar na Fila", "Entrar")),
                            ImVec2(join_w, join_h),
                            theme.accent,
                            IM_COL32(10, 16, 24, 255),
                            theme,
                            full || !state.connected)) {
                        if (callbacks.on_koth_join) {
                            callbacks.on_koth_join(r);
                        }
                    }

                    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + ch + 8.0f));
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
        return;
    }

    // =========================================================================
    // CASE B: INSIDE A KOTH / CREW BATTLE ROOM -> ARENA | QUEUE/TEAMS | CHAT
    // =========================================================================
    const auto& kr = state.koth_room;
    const bool is_host = (!self_id.empty() && kr.host_id == self_id);

    std::vector<const KothMember*> team_a_members;
    std::vector<const KothMember*> team_b_members;
    const KothMember* p1_member = nullptr;
    const KothMember* p2_member = nullptr;
    int a_alive_count = 0;
    int b_alive_count = 0;
    std::string my_team = "A";

    if (kr.crew_mode) {
        for (const auto& m : kr.members) {
            if (!self_id.empty() && m.id == self_id) my_team = (m.team == "B") ? "B" : "A";
            if (m.team == "B") {
                team_b_members.push_back(&m);
                if (!m.eliminated) {
                    ++b_alive_count;
                    if (!p2_member) p2_member = &m;
                }
            } else {
                team_a_members.push_back(&m);
                if (!m.eliminated) {
                    ++a_alive_count;
                    if (!p1_member) p1_member = &m;
                }
            }
        }
    } else {
        if (!kr.members.empty()) p1_member = &kr.members[0];
        if (kr.members.size() >= 2) p2_member = &kr.members[1];
    }

    const bool has_pair = (p1_member != nullptr && p2_member != nullptr);
    const bool is_p1 = (!self_id.empty() && p1_member && p1_member->id == self_id);
    const bool is_p2 = (!self_id.empty() && p2_member && p2_member->id == self_id);

    const float avail_cols_w = std::max(360.0f, total_w - gap * 2.0f);
    float arena_w = 360.0f;
    float queue_w = 300.0f;
    float chat_w = 360.0f;
    if (is_widescreen) {
        arena_w = std::clamp(std::floor(total_w * 0.34f), 340.0f, 440.0f);
        queue_w = std::clamp(std::floor(total_w * 0.28f), 270.0f, 360.0f);
        chat_w = std::max(240.0f, avail_cols_w - arena_w - queue_w);
    } else {
        arena_w = std::floor(avail_cols_w * 0.36f);
        queue_w = std::floor(avail_cols_w * 0.30f);
        chat_w = std::max(160.0f, avail_cols_w - arena_w - queue_w);
    }

    // 1. ARENA (KING VS CHALLENGER / TEAM A VS TEAM B + CONTROLS)
    ImGui::BeginChild("##KothArenaCol", ImVec2(arena_w, body_h), true);
    {
        const std::string gstem = std::filesystem::path(kr.game).stem().string();
        ImGui::TextColored(theme.accent, "%s", kr.crew_mode ? "CREW BATTLE" : "KING OF THE HILL");
        ImGui::SameLine();
        ImGui::TextColored(theme.muted, "- %s (%df %s)", gstem.c_str(), kr.delay_frames, kr.mode.c_str());
        ImGui::Separator();
        ImGui::Spacing();

        const float iw = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // P1 vs P2 banner card
        const float k_line_h = ImGui::GetTextLineHeight();
        const ImVec2 a0 = ImGui::GetCursorScreenPos();
        const float ah = std::max(std::round(88.0f * ui_scale), std::round(k_line_h * 3.0f + 28.0f));
        dl->AddRectFilled(a0, ImVec2(a0.x + iw, a0.y + ah), to_imu32(theme.card_bg), 8.0f);
        dl->AddRect(a0, ImVec2(a0.x + iw, a0.y + ah), kr.in_match ? to_imu32(theme.green) : to_imu32(theme.accent), 8.0f, 0, 1.8f);

        const std::string p1_name = p1_member ? p1_member->name : (kr.crew_mode ? tr(lang, "Eliminated", "Eliminado", "Eliminado") : "-");
        const std::string p2_name = p2_member ? p2_member->name : tr(lang, "Waiting...", "Aguardando...", "Esperando...");

        const char* p1_lbl = kr.crew_mode ? tr(lang, "TEAM A (P1)", "TIME A (P1)", "EQUIPO A (P1)") : tr(lang, "KING (P1)", "REI (P1)", "REY (P1)");
        const char* p2_lbl = kr.crew_mode ? tr(lang, "TEAM B (P2)", "TIME B (P2)", "EQUIPO B (P2)") : tr(lang, "CHALLENGER (P2)", "DESAFIANTE (P2)", "RETADOR (P2)");
        const ImU32 p1_col = kr.crew_mode ? IM_COL32(96, 165, 250, 255) : IM_COL32(250, 204, 21, 255);
        const ImU32 p2_col = kr.crew_mode ? IM_COL32(248, 113, 113, 255) : to_imu32(theme.accent);
        const ImVec2 vs_ts = ImGui::CalcTextSize("VS");
        const float mid_x = a0.x + iw * 0.5f;
        const float half_clip_pad = vs_ts.x * 0.5f + 8.0f;

        dl->PushClipRect(ImVec2(a0.x + 8.0f, a0.y + 4.0f), ImVec2(std::max(a0.x + 20.0f, mid_x - half_clip_pad), a0.y + ah - 4.0f), true);
        dl->AddText(ImVec2(a0.x + 12.0f, a0.y + 8.0f), p1_col, p1_lbl);
        dl->AddText(ImVec2(a0.x + 12.0f, a0.y + 12.0f + k_line_h), p1_member ? to_imu32(theme.text) : to_imu32(theme.muted), p1_name.c_str());
        char sub_l[64];
        if (kr.crew_mode) {
            std::snprintf(sub_l, sizeof(sub_l), "%s: %d  (%d/%zu)", tr(lang, "Pts", "Pts", "Pts"), kr.team_a_wins, a_alive_count, team_a_members.size());
        } else {
            std::snprintf(sub_l, sizeof(sub_l), "%s: %d", tr(lang, "Streak", "Sequência", "Racha"), kr.win_streak);
        }
        dl->AddText(ImVec2(a0.x + 12.0f, a0.y + 16.0f + k_line_h * 2.0f), kr.crew_mode ? p1_col : to_imu32(theme.green), sub_l);
        dl->PopClipRect();

        dl->AddText(ImVec2(mid_x - vs_ts.x * 0.5f, a0.y + (ah - vs_ts.y) * 0.5f), to_imu32(theme.muted), "VS");

        dl->PushClipRect(ImVec2(mid_x + half_clip_pad, a0.y + 4.0f), ImVec2(a0.x + iw - 8.0f, a0.y + ah - 4.0f), true);
        const ImVec2 cl_ts = ImGui::CalcTextSize(p2_lbl);
        const ImVec2 p2_ts = ImGui::CalcTextSize(p2_name.c_str());
        dl->AddText(ImVec2(a0.x + iw - cl_ts.x - 12.0f, a0.y + 8.0f), p2_col, p2_lbl);
        dl->AddText(ImVec2(a0.x + iw - p2_ts.x - 12.0f, a0.y + 12.0f + k_line_h),
            p2_member ? to_imu32(theme.text) : to_imu32(theme.muted), p2_name.c_str());
        if (kr.in_match) {
            const char* live = tr(lang, "PLAYING LIVE", "JOGANDO AO VIVO", "JUGANDO EN VIVO");
            const ImVec2 lts = ImGui::CalcTextSize(live);
            dl->AddText(ImVec2(a0.x + iw - lts.x - 12.0f, a0.y + 16.0f + k_line_h * 2.0f), to_imu32(theme.green), live);
        } else if (kr.crew_mode) {
            char sub_r[64];
            std::snprintf(sub_r, sizeof(sub_r), "%s: %d  (%d/%zu)", tr(lang, "Pts", "Pts", "Pts"), kr.team_b_wins, b_alive_count, team_b_members.size());
            const ImVec2 rts = ImGui::CalcTextSize(sub_r);
            dl->AddText(ImVec2(a0.x + iw - rts.x - 12.0f, a0.y + 16.0f + k_line_h * 2.0f), p2_col, sub_r);
        }
        dl->PopClipRect();
        ImGui::Dummy(ImVec2(iw, ah));

        if (kr.crew_mode && !kr.crew_winner.empty()) {
            ImGui::Spacing();
            const bool a_won = (kr.crew_winner == "A");
            ImGui::TextColored(a_won ? ImVec4(0.38f, 0.65f, 0.98f, 1.0f) : ImVec4(0.97f, 0.44f, 0.44f, 1.0f),
                "%s %s",
                a_won ? tr(lang, "TEAM A", "TIME A", "EQUIPO A") : tr(lang, "TEAM B", "TIME B", "EQUIPO B"),
                tr(lang, "WINS THE CREW BATTLE!", "VENCEU A CREW BATTLE!", "¡GANÓ LA CREW BATTLE!"));
        }

        ImGui::Spacing();

        // Crew team switch buttons
        if (kr.crew_mode && !kr.in_match) {
            const float hw = (iw - 6.0f) * 0.5f;
            if (koth_button(
                    "##KothJoinTeamA",
                    tr(lang, "Team A", "Time A", "Equipo A"),
                    ImVec2(hw, std::round(28.0f * ui_scale)),
                    my_team == "A" ? ImVec4(0.18f, 0.36f, 0.62f, 1.0f) : theme.card_bg,
                    IM_COL32(255, 255, 255, 255),
                    theme,
                    my_team == "A")) {
                if (callbacks.on_koth_set_team) callbacks.on_koth_set_team("A");
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (koth_button(
                    "##KothJoinTeamB",
                    tr(lang, "Team B", "Time B", "Equipo B"),
                    ImVec2(hw, std::round(28.0f * ui_scale)),
                    my_team == "B" ? ImVec4(0.62f, 0.20f, 0.20f, 1.0f) : theme.card_bg,
                    IM_COL32(255, 255, 255, 255),
                    theme,
                    my_team == "B")) {
                if (callbacks.on_koth_set_team) callbacks.on_koth_set_team("B");
            }
            ImGui::Spacing();
        }

        // Start match / Watch live buttons
        const float bh = std::round(34.0f * ui_scale);
        if ((is_host || is_p1) && !kr.in_match) {
            const bool can_start = has_pair;
            if (koth_button(
                    "##KothStartBtn",
                    tr(lang, "Start Match (P1 vs P2)", "Iniciar Partida (P1 vs P2)", "Iniciar Partida (P1 vs P2)"),
                    ImVec2(iw, bh),
                    theme.green,
                    IM_COL32(10, 20, 14, 255),
                    theme,
                    !can_start)) {
                if (callbacks.on_koth_start) callbacks.on_koth_start();
            }
            ImGui::Spacing();
        }

        if (kr.in_match && !is_p1 && !is_p2 && has_pair) {
            if (koth_button(
                    "##KothWatchBtn",
                    tr(lang, "Watch Live", "Assistir ao Vivo", "Ver en Vivo"),
                    ImVec2(iw, bh),
                    theme.accent,
                    IM_COL32(10, 16, 24, 255),
                    theme)) {
                if (callbacks.on_watch_match) {
                    LiveMatch lm;
                    lm.p1_name = p1_member->name;
                    lm.p2_name = p2_member->name;
                    lm.p1_country = p1_member->country;
                    lm.p2_country = p2_member->country;
                    lm.emulator = kr.emulator;
                    lm.game = kr.game;
                    callbacks.on_watch_match(lm);
                }
            }
            ImGui::Spacing();
        }

        // Result reporting (mutual confirmation for P1/P2)
        if (has_pair && (is_p1 || is_p2)) {
            ImGui::TextColored(theme.sub, "%s", tr(lang, "REPORT MATCH RESULT", "REPORTAR RESULTADO", "REPORTAR RESULTADO"));
            const float hw = (iw - 6.0f) * 0.5f;
            const std::string my_side = is_p1 ? "P1" : "P2";
            const std::string opp_side = is_p1 ? "P2" : "P1";
            if (koth_button("##KothIWon", tr(lang, "I Won", "Eu Venci", "Yo Gané"), ImVec2(hw, std::round(30.0f * ui_scale)), theme.green, IM_COL32(10, 20, 14, 255), theme)) {
                if (callbacks.on_koth_report) callbacks.on_koth_report(my_side, false);
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (koth_button("##KothILost", tr(lang, "I Lost", "Eu Perdi", "Yo Perdí"), ImVec2(hw, std::round(30.0f * ui_scale)), theme.red, IM_COL32(255, 255, 255, 255), theme)) {
                if (callbacks.on_koth_report) callbacks.on_koth_report(opp_side, false);
            }
            if (!kr.p1_report.empty() || !kr.p2_report.empty()) {
                ImGui::TextColored(theme.muted, "P1: %s | P2: %s",
                    kr.p1_report.empty() ? "-" : kr.p1_report.c_str(),
                    kr.p2_report.empty() ? "-" : kr.p2_report.c_str());
            }
            ImGui::Spacing();
        }

        // Host override buttons (resolve disputes or AFK)
        if (is_host && has_pair) {
            ImGui::TextColored(theme.sub, "%s", tr(lang, "HOST OVERRIDE", "DECISÃO DO HOST", "DECISIÓN DEL HOST"));
            const float hw = (iw - 6.0f) * 0.5f;
            if (koth_button("##KothHostP1", tr(lang, "P1 Won", "P1 Venceu", "P1 Ganó"), ImVec2(hw, std::round(26.0f * ui_scale)), theme.card_bg, to_imu32(theme.accent), theme)) {
                if (callbacks.on_koth_report) callbacks.on_koth_report("P1", true);
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (koth_button("##KothHostP2", tr(lang, "P2 Won", "P2 Venceu", "P2 Ganó"), ImVec2(hw, std::round(26.0f * ui_scale)), theme.card_bg, to_imu32(theme.accent), theme)) {
                if (callbacks.on_koth_report) callbacks.on_koth_report("P2", true);
            }
            ImGui::Spacing();
        }

        ImGui::Separator();
        ImGui::Spacing();

        const float hw = (iw - 6.0f) * 0.5f;
        if (kr.crew_mode) {
            if (koth_button(
                    "##KothCrewResetBtn",
                    tr(lang, "Reset Crew", "Resetar Times", "Reiniciar"),
                    ImVec2(hw, std::round(28.0f * ui_scale)),
                    theme.card_bg,
                    to_imu32(theme.text),
                    theme,
                    !is_host || kr.in_match)) {
                if (callbacks.on_koth_crew_reset) callbacks.on_koth_crew_reset();
            }
        } else {
            if (koth_button(
                    "##KothSkipBtn",
                    tr(lang, "Skip Turn", "Ir pro Fim", "Ir al Final"),
                    ImVec2(hw, std::round(28.0f * ui_scale)),
                    theme.card_bg,
                    to_imu32(theme.text),
                    theme,
                    kr.in_match || kr.members.size() <= 1)) {
                if (callbacks.on_koth_skip) callbacks.on_koth_skip();
            }
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (koth_button(
                "##KothLeaveBtn",
                tr(lang, "Leave Room", "Sair da Sala", "Salir"),
                ImVec2(hw, std::round(28.0f * ui_scale)),
                theme.red,
                IM_COL32(255, 255, 255, 255),
                theme)) {
            if (callbacks.on_koth_leave) callbacks.on_koth_leave();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    // 2. QUEUE ORDER / CREW ROSTERS
    ImGui::BeginChild("##KothQueueCol", ImVec2(queue_w, body_h), true);
    {
        if (kr.crew_mode) {
            ImGui::TextColored(theme.accent, "%s (%zu/%d)",
                tr(lang, "CREW ROSTERS", "TIMES", "EQUIPOS"), kr.members.size(), kr.max_players);
            ImGui::Separator();

            ImGui::BeginChild("##KothQueueScroll", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false);
            auto render_team_list = [&](const char* title, ImU32 color, const std::vector<const KothMember*>& members, const KothMember* active_m) {
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s (%zu)", title, members.size());
                if (members.empty()) {
                    ImGui::TextColored(theme.muted, "  -");
                }
                for (size_t i = 0; i < members.size(); ++i) {
                    const auto& m = *members[i];
                    const float rw = ImGui::GetContentRegionAvail().x;
                    const float rh = std::round(36.0f * ui_scale);
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    const ImVec2 p0 = ImGui::GetCursorScreenPos();
                    const bool is_me = (!self_id.empty() && m.id == self_id);
                    const bool is_active = (active_m && active_m->id == m.id);

                    dl->AddRectFilled(p0, ImVec2(p0.x + rw, p0.y + rh),
                        is_me ? to_imu32(theme.sel_bg) : to_imu32(theme.card_bg), 7.0f);
                    dl->AddRect(p0, ImVec2(p0.x + rw, p0.y + rh),
                        is_active ? color : to_imu32(theme.border), 7.0f);

                    draw_country_flag(dl, atlas, ImVec2(p0.x + 10.0f, p0.y + (rh - 12.0f) * 0.5f), ImVec2(18.0f, 12.0f), m.country, theme);

                    const char* badge = m.eliminated
                        ? "KO"
                        : (is_active ? tr(lang, "ACTIVE", "ATIVO", "ACTIVO") : "");
                    const ImVec2 bts = ImGui::CalcTextSize(badge);
                    const float name_max_x = (badge[0] != '\0') ? (p0.x + rw - bts.x - 16.0f) : (p0.x + rw - 10.0f);
                    dl->PushClipRect(ImVec2(p0.x + 32.0f, p0.y + 2.0f), ImVec2(std::max(p0.x + 48.0f, name_max_x), p0.y + rh - 2.0f), true);
                    dl->AddText(ImVec2(p0.x + 34.0f, p0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f),
                        m.eliminated ? to_imu32(theme.muted) : to_imu32(theme.text), m.name.c_str());
                    dl->PopClipRect();
                    if (badge[0] != '\0') {
                        dl->AddText(ImVec2(p0.x + rw - bts.x - 10.0f, p0.y + (rh - bts.y) * 0.5f),
                            m.eliminated ? to_imu32(theme.red) : color, badge);
                    }
                    ImGui::Dummy(ImVec2(rw, rh));
                }
                ImGui::Spacing();
            };

            render_team_list(tr(lang, "TEAM A", "TIME A", "EQUIPO A"), IM_COL32(96, 165, 250, 255), team_a_members, p1_member);
            ImGui::Separator();
            ImGui::Spacing();
            render_team_list(tr(lang, "TEAM B", "TIME B", "EQUIPO B"), IM_COL32(248, 113, 113, 255), team_b_members, p2_member);
            ImGui::EndChild();
        } else {
            ImGui::TextColored(theme.accent, "%s (%zu/%d)",
                tr(lang, "QUEUE", "FILA", "COLA"), kr.members.size(), kr.max_players);
            ImGui::Separator();

            ImGui::BeginChild("##KothQueueScroll", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false);
            for (size_t i = 0; i < kr.members.size(); ++i) {
                const auto& m = kr.members[i];
                const float rw = ImGui::GetContentRegionAvail().x;
                const float rh = std::round(40.0f * ui_scale);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                const bool is_me = (!self_id.empty() && m.id == self_id);

                dl->AddRectFilled(p0, ImVec2(p0.x + rw, p0.y + rh),
                    is_me ? to_imu32(theme.sel_bg) : to_imu32(theme.card_bg), 7.0f);
                dl->AddRect(p0, ImVec2(p0.x + rw, p0.y + rh),
                    i == 0 ? IM_COL32(250, 204, 21, 255) : (i == 1 ? to_imu32(theme.accent) : to_imu32(theme.border)), 7.0f);

                char pos_buf[16];
                std::snprintf(pos_buf, sizeof(pos_buf), "#%zu", i + 1);
                dl->AddText(ImVec2(p0.x + 8.0f, p0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f),
                    i == 0 ? IM_COL32(250, 204, 21, 255) : to_imu32(theme.sub), pos_buf);

                draw_country_flag(dl, atlas, ImVec2(p0.x + 34.0f, p0.y + (rh - 12.0f) * 0.5f), ImVec2(18.0f, 12.0f), m.country, theme);

                const char* role_tag = (i == 0)
                    ? tr(lang, "KING", "REI", "REY")
                    : (i == 1 ? tr(lang, "NEXT", "DESAFIANTE", "RETADOR") : "");
                const ImVec2 rts = ImGui::CalcTextSize(role_tag);
                const float name_max_x = (role_tag[0] != '\0') ? (p0.x + rw - rts.x - 16.0f) : (p0.x + rw - 10.0f);
                dl->PushClipRect(ImVec2(p0.x + 56.0f, p0.y + 2.0f), ImVec2(std::max(p0.x + 68.0f, name_max_x), p0.y + rh - 2.0f), true);
                dl->AddText(ImVec2(p0.x + 58.0f, p0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f), to_imu32(theme.text), m.name.c_str());
                dl->PopClipRect();
                if (role_tag[0] != '\0') {
                    dl->AddText(ImVec2(p0.x + rw - rts.x - 10.0f, p0.y + (rh - rts.y) * 0.5f),
                        i == 0 ? IM_COL32(250, 204, 21, 255) : to_imu32(theme.accent), role_tag);
                }
                ImGui::Dummy(ImVec2(rw, rh));
            }
            ImGui::EndChild();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, gap);

    // 3. KOTH ROOM CHAT
    ImGui::BeginChild("##KothChatCol", ImVec2(chat_w, body_h), true);
    {
        ImGui::TextColored(theme.accent, "%s", tr(lang, "ROOM CHAT", "CHAT DA SALA", "CHAT DE LA SALA"));
        ImGui::Separator();

        const float input_h = ImGui::GetFrameHeight() + 8.0f;
        const float log_h = std::max(60.0f, ImGui::GetContentRegionAvail().y - input_h);
        ImGui::BeginChild("##KothChatLog", ImVec2(0.0f, log_h), false);
        for (const auto& msg : kr.chat_messages) {
            ImGui::TextColored(theme.muted, "[%s]", msg.timestamp.c_str());
            ImGui::SameLine();
            ImGui::TextColored(msg.is_system ? theme.accent : theme.green, "%s:", msg.sender.c_str());
            ImGui::SameLine();
            ImGui::TextWrapped("%s", msg.text.c_str());
        }
        if (state.koth_room.scroll_to_bottom) {
            ImGui::SetScrollHereY(1.0f);
            state.koth_room.scroll_to_bottom = false;
        }
        ImGui::EndChild();

        const float send_w = std::round(74.0f * ui_scale);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - send_w - 6.0f);
        const bool enter_pressed = ImGui::InputTextWithHint(
            "##KothChatInput",
            tr(lang, "Message...", "Mensagem...", "Mensaje..."),
            state.koth_room.chat_input,
            sizeof(state.koth_room.chat_input),
            ImGuiInputTextFlags_EnterReturnsTrue
        );
        if (enter_pressed) {
            ImGui::SetKeyboardFocusHere(-1);
        }
        ImGui::SameLine();
        const bool send_clicked = ImGui::Button(tr(lang, "Send##KothSend", "Enviar##KothSend", "Enviar##KothSend"), ImVec2(send_w, 0.0f));
        if ((enter_pressed || send_clicked) && state.koth_room.chat_input[0] != '\0') {
            if (callbacks.on_koth_chat) {
                callbacks.on_koth_chat(state.koth_room.chat_input);
            }
            state.koth_room.chat_input[0] = '\0';
            state.koth_room.scroll_to_bottom = true;
        }
    }
    ImGui::EndChild();
}

} // namespace client::ui
