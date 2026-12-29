#include "ui/Modals.hpp"
#include "ui/I18n.hpp"
#include "core/AppVersion.hpp"
#include "core/SpeedrunStore.hpp"
#include "netcode/VoiceChat.hpp"
#include "ui/FileDialogs.hpp"
#include "ui/LobbyView.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#endif

namespace client::ui {

namespace {

constexpr const char* kEmulators[] = { "bsnes" };
constexpr const char* kFormats[]   = { "FT2 (First to 2)", "FT3 (First to 3)" };
constexpr const char* kModes[]     = { "P2P (Direct UDP)", "RELAY (UDP Relay)" };
constexpr const char* kLanguages[] = { "English (en)", "Español (es)", "Português (pt)" };
constexpr const char* kRooms[]     = { "SNES (bsnes) - Main Lobby" };

void center_next_modal(float width, float height) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float w = std::min(width, std::max(320.0f, vp->WorkSize.x - 24.0f));
    const float h = std::min(height, std::max(240.0f, vp->WorkSize.y - 24.0f));
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
}

bool input_text_string(const char* label, std::string& value, size_t max_len = 512) {
    std::vector<char> buf(std::max(max_len, value.size() + 1), '\0');
    std::snprintf(buf.data(), buf.size(), "%s", value.c_str());
    if (ImGui::InputText(label, buf.data(), buf.size())) {
        value = buf.data();
        return true;
    }
    return false;
}

struct BsnesAvSettings {
    // Video
    int luminance = 100;
    int saturation = 100;
    int gamma = 150;
    bool dimming = true;
    bool snow = false;
    int output_idx = 1; // 0: Center, 1: Scale, 2: Stretch
    bool aspect_correction = true;
    bool overscan = false;
    bool blur = false;
    int filter_idx = 0;
    int shader_idx = 1; // 0: None, 1: Blur
    bool video_blocking = false;
    int startup_mode = 0; // 0: Windowed, 1: Maximized, 2: Fullscreen

    // Audio
    bool mute = false;
    bool mute_unfocused = false;
    int volume = 100;
    int balance = 50;
    int freq_idx = 2; // 0: 32000, 1: 44100, 2: 48000, 3: 96000
    int latency = 32;
    bool audio_blocking = true;
    bool audio_dynamic = false;
};

constexpr const char* kOutputs[] = { "Center", "Scale", "Stretch" };
constexpr const char* kFilters[] = {
    "None", "Scanlines (Light)", "Scanlines (Dark)", "Scanlines (Black)",
    "Pixellate2x", "Scale2x", "2xSaI", "Super 2xSaI", "Super Eagle",
    "LQ2x", "HQ2x", "NTSC (RF)", "NTSC (Composite)", "NTSC (S-Video)", "NTSC (RGB)"
};
constexpr const char* kShaders[] = { "None", "Blur" };
constexpr int kFreqs[] = { 32000, 44100, 48000, 96000 };
constexpr const char* kFreqLabels[] = { "32000 Hz", "44100 Hz", "48000 Hz", "96000 Hz" };

std::filesystem::path find_bsnes_settings_bml(const core::EmulatorRegistry& registry, bool for_write) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path exe_bml;
    if (const auto* cfg = registry.find_by_id("bsnes"); cfg && !cfg->executable_path.empty()) {
        exe_bml = fs::path(cfg->executable_path).parent_path() / "settings.bml";
        if (fs::exists(exe_bml, ec)) return exe_bml;
    }
#ifdef _WIN32
    if (const char* local = std::getenv("LOCALAPPDATA")) {
        fs::path p = fs::path(local) / "bsnes" / "settings.bml";
        if (fs::exists(p, ec)) return p;
    }
    if (const char* roaming = std::getenv("APPDATA")) {
        fs::path p = fs::path(roaming) / "bsnes" / "settings.bml";
        if (fs::exists(p, ec)) return p;
    }
#endif
    if (for_write && !exe_bml.empty()) return exe_bml;
    return fs::path("settings.bml");
}

void load_bsnes_av_settings(const core::EmulatorRegistry& registry, BsnesAvSettings& out) {
    out = BsnesAvSettings{};
    const auto path = find_bsnes_settings_bml(registry, false);
    std::ifstream ifs(path);
    if (!ifs.is_open()) return;

    std::string section;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line[0] != ' ') {
            section = line;
            continue;
        }
        const auto pos = line.find(": ");
        if (pos == std::string::npos) continue;
        const std::string key = line.substr(2, pos - 2);
        const std::string val = line.substr(pos + 2);
        auto as_bool = [&](bool def) { return val == "true" ? true : (val == "false" ? false : def); };
        auto as_int = [&](int def) {
            try { return std::stoi(val); } catch (...) { return def; }
        };

        if (section == "Video") {
            if (key == "Luminance") out.luminance = std::clamp(as_int(100), 0, 200);
            else if (key == "Saturation") out.saturation = std::clamp(as_int(100), 0, 200);
            else if (key == "Gamma") out.gamma = std::clamp(as_int(150), 100, 200);
            else if (key == "Dimming") out.dimming = as_bool(true);
            else if (key == "Snow") out.snow = as_bool(false);
            else if (key == "Output") {
                for (int i = 0; i < 3; ++i) if (val == kOutputs[i]) out.output_idx = i;
            }
            else if (key == "AspectCorrection") out.aspect_correction = as_bool(true);
            else if (key == "Overscan") out.overscan = as_bool(false);
            else if (key == "Blur") out.blur = as_bool(false);
            else if (key == "Filter") {
                for (int i = 0; i < IM_ARRAYSIZE(kFilters); ++i) if (val == kFilters[i]) out.filter_idx = i;
            }
            else if (key == "Shader") {
                out.shader_idx = (val == "None") ? 0 : 1;
            }
            else if (key == "Blocking") out.video_blocking = as_bool(false);
            else if (key == "StartupMode") {
                if (val == "Maximized") out.startup_mode = 1;
                else if (val == "Fullscreen") out.startup_mode = 2;
                else out.startup_mode = 0;
            }
        } else if (section == "Audio") {
            if (key == "Mute") out.mute = as_bool(false);
            else if (key == "MuteUnfocused") out.mute_unfocused = as_bool(false);
            else if (key == "Volume") out.volume = std::clamp(as_int(100), 0, 200);
            else if (key == "Balance") out.balance = std::clamp(as_int(50), 0, 100);
            else if (key == "Frequency") {
                const int f = as_int(48000);
                for (int i = 0; i < 4; ++i) if (f == kFreqs[i]) out.freq_idx = i;
            }
            else if (key == "Latency") {
                const int v = as_int(32);
                out.latency = (v > 100) ? 32 : std::clamp(v, 0, 100);
            }
            else if (key == "Blocking") out.audio_blocking = as_bool(true);
            else if (key == "Dynamic") out.audio_dynamic = as_bool(false);
        }
    }
}

std::vector<std::string> read_bml_lines(const std::filesystem::path& path) {
    std::vector<std::string> lines;
    std::ifstream ifs(path);
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

void write_bml_lines(const std::filesystem::path& path, const std::vector<std::string>& lines) {
    std::ofstream ofs(path, std::ios::trunc);
    for (const auto& l : lines) {
        ofs << l << '\n';
    }
}

void set_bml_path(std::vector<std::string>& lines, const std::string& path_str, const std::string& val) {
    std::vector<std::string> parts;
    {
        std::stringstream ss(path_str);
        std::string item;
        while (std::getline(ss, item, '/')) {
            if (!item.empty()) parts.push_back(item);
        }
    }
    if (parts.empty()) return;

    int block_start = 0;
    int block_end = static_cast<int>(lines.size());

    for (size_t depth = 0; depth < parts.size(); ++depth) {
        const int indent = static_cast<int>(depth) * 2;
        const std::string pad(static_cast<size_t>(indent), ' ');
        const std::string& name = parts[depth];
        const bool is_leaf = (depth + 1 == parts.size());

        int found_idx = -1;
        int found_end = block_end;
        for (int i = block_start; i < block_end; ++i) {
            const std::string& l = lines[i];
            if (l.empty()) continue;
            int l_indent = 0;
            while (l_indent < static_cast<int>(l.size()) && l[l_indent] == ' ') ++l_indent;
            if (l_indent < indent) {
                if (found_idx >= 0) { found_end = i; break; }
                break;
            }
            if (l_indent == indent) {
                if (found_idx >= 0) { found_end = i; break; }
                const std::string rest = l.substr(static_cast<size_t>(indent));
                if (rest == name || rest.rfind(name + ":", 0) == 0) {
                    found_idx = i;
                }
            }
        }

        if (is_leaf) {
            const std::string entry = val.empty() ? (pad + name) : (pad + name + ": " + val);
            if (found_idx >= 0) {
                lines[found_idx] = entry;
            } else {
                lines.insert(lines.begin() + block_end, entry);
            }
            return;
        }

        if (found_idx < 0) {
            lines.insert(lines.begin() + block_end, pad + name);
            found_idx = block_end;
            found_end = block_end + 1;
        }
        block_start = found_idx + 1;
        block_end = found_end;
    }
}

std::string get_bml_path(const std::vector<std::string>& lines, const std::string& target_path) {
    std::vector<std::string> stack;
    for (const auto& l : lines) {
        if (l.empty()) continue;
        int indent = 0;
        while (indent < static_cast<int>(l.size()) && l[indent] == ' ') ++indent;
        const size_t depth = static_cast<size_t>(indent / 2);
        const std::string rest = l.substr(static_cast<size_t>(indent));
        const auto colon = rest.find(": ");
        const std::string key = (colon == std::string::npos) ? rest : rest.substr(0, colon);
        const std::string val = (colon == std::string::npos) ? "" : rest.substr(colon + 2);
        if (stack.size() > depth) stack.resize(depth);
        stack.push_back(key);

        std::string full;
        for (size_t i = 0; i < stack.size(); ++i) {
            if (i > 0) full += '/';
            full += stack[i];
        }
        if (full == target_path) {
            return val;
        }
    }
    return "";
}

void set_bml_key(std::vector<std::string>& lines, const std::string& sec, const std::string& key, const std::string& val) {
    set_bml_path(lines, sec + "/" + key, val);
}

void save_bsnes_av_settings(const core::EmulatorRegistry& registry, const BsnesAvSettings& s) {
    const auto path = find_bsnes_settings_bml(registry, true);
    auto lines = read_bml_lines(path);
    auto set_bml = [&](const std::string& sec, const std::string& key, const std::string& val) {
        set_bml_key(lines, sec, key, val);
    };

    auto bstr = [](bool b) -> std::string { return b ? "true" : "false"; };
    set_bml("Video", "Luminance", std::to_string(s.luminance));
    set_bml("Video", "Saturation", std::to_string(s.saturation));
    set_bml("Video", "Gamma", std::to_string(s.gamma));
    set_bml("Video", "Dimming", bstr(s.dimming));
    set_bml("Video", "Snow", bstr(s.snow));
    set_bml("Video", "Output", kOutputs[s.output_idx]);
    set_bml("Video", "AspectCorrection", bstr(s.aspect_correction));
    set_bml("Video", "Overscan", bstr(s.overscan));
    set_bml("Video", "Blur", bstr(s.blur));
    set_bml("Video", "Filter", kFilters[s.filter_idx]);
    set_bml("Video", "Shader", kShaders[s.shader_idx]);
    set_bml("Video", "Blocking", bstr(s.video_blocking));
    static constexpr const char* kStartupModes[] = { "Windowed", "Maximized", "Fullscreen" };
    set_bml("Video", "StartupMode", kStartupModes[std::clamp(s.startup_mode, 0, 2)]);

    set_bml("Audio", "Mute", bstr(s.mute));
    set_bml("Audio", "MuteUnfocused", bstr(s.mute_unfocused));
    set_bml("Audio", "Volume", std::to_string(s.volume));
    set_bml("Audio", "Balance", std::to_string(s.balance));
    set_bml("Audio", "Frequency", std::to_string(kFreqs[s.freq_idx]));
    set_bml("Audio", "Latency", std::to_string(s.latency));
    set_bml("Audio", "Blocking", bstr(s.audio_blocking));
    set_bml("Audio", "Dynamic", bstr(s.audio_dynamic));

    write_bml_lines(path, lines);
}

void render_settings_modal(LobbyState& state, core::EmulatorRegistry& registry, const ThemePalette& theme, const ModalCallbacks& callbacks, netcode::AutoUpdater* updater) {
    static bool loaded = false;
    static BsnesAvSettings av;
    static std::vector<std::string> cap_devs;
    static std::vector<std::string> out_devs;

    const int lang = state.profile.language_idx;
    center_next_modal(620.0f, 700.0f);
    bool open = true;
    const char* set_title = tr(lang, "Settings###Modal1", "Configurações###Modal1", "Ajustes###Modal1");
    if (ImGui::BeginPopupModal(set_title, &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (!loaded) {
            load_bsnes_av_settings(registry, av);
            cap_devs = netcode::VoiceChat::list_input_devices();
            out_devs = netcode::VoiceChat::list_output_devices();
            loaded = true;
        }

        ImGui::BeginChild("##SettingsScroll", ImVec2(0.0f, -50.0f), false);
        if (ImGui::BeginTabBar("##SettingsTabs")) {
            if (ImGui::BeginTabItem(tr(lang, "Video##Tab", "Vídeo##Tab", "Video##Tab"))) {
                ImGui::Spacing();
                ImGui::TextColored(theme.accent, "%s", tr(lang, "VIDEO SETTINGS", "CONFIGURAÇÕES DE VÍDEO", "AJUSTES DE VIDEO"));
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::SliderInt(tr(lang, "Luminance (%)", "Luminância (%)", "Luminancia (%)"), &av.luminance, 0, 200);
                ImGui::SliderInt(tr(lang, "Saturation (%)", "Saturação (%)", "Saturación (%)"), &av.saturation, 0, 200);
                ImGui::SliderInt(tr(lang, "Gamma (%)", "Gama (%)", "Gamma (%)"), &av.gamma, 100, 200);
                ImGui::Combo(tr(lang, "Output Mode", "Modo de Saída", "Modo de Salida"), &av.output_idx, kOutputs, IM_ARRAYSIZE(kOutputs));
                ImGui::Combo(tr(lang, "Filter", "Filtro", "Filtro"), &av.filter_idx, kFilters, IM_ARRAYSIZE(kFilters));
                ImGui::Combo(tr(lang, "Shader", "Shader", "Shader"), &av.shader_idx, kShaders, IM_ARRAYSIZE(kShaders));
                ImGui::Spacing();
                ImGui::Checkbox(tr(lang, "Aspect Correction", "Correção de Proporção", "Corrección de Aspecto"), &av.aspect_correction);
                ImGui::SameLine(285.0f);
                ImGui::Checkbox(tr(lang, "Show Overscan Area", "Mostrar Área Overscan", "Mostrar Área Overscan"), &av.overscan);

                ImGui::Checkbox(tr(lang, "Blur Emulation", "Emulação de Blur", "Emulación de Blur"), &av.blur);
                ImGui::SameLine(285.0f);
                ImGui::Checkbox(tr(lang, "Dim Video When Idle", "Escurecer ao Pausar", "Oscurecer en Pausa"), &av.dimming);

                ImGui::Checkbox(tr(lang, "Draw Snow Effect When Idle", "Efeito Neve ao Pausar", "Efecto Nieve en Pausa"), &av.snow);
                ImGui::SameLine(285.0f);
                av.video_blocking = false;
                ImGui::BeginDisabled();
                ImGui::Checkbox(tr(lang, "Synchronize Video (VSync)", "Sincronizar Vídeo (VSync)", "Sincronizar Video (VSync)"), &av.video_blocking);
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", tr(lang,
                        "Disabled to prevent input lag and audio crackling during rollback netplay.",
                        "Desativado para evitar lag de entrada e estalos no áudio durante o netplay.",
                        "Desactivado para evitar retraso de entrada y chasquidos de audio en netplay."));
                }

                ImGui::Spacing();
                ImGui::TextColored(theme.sub, "%s", tr(lang, "Startup Window Mode", "Modo de Janela Inicial", "Modo de Ventana Inicial"));
                if (ImGui::RadioButton(tr(lang, "Windowed", "Janela", "Ventana"), av.startup_mode == 0)) av.startup_mode = 0;
                ImGui::SameLine(200.0f);
                if (ImGui::RadioButton(tr(lang, "Maximized", "Maximizado", "Maximizado"), av.startup_mode == 1)) av.startup_mode = 1;
                ImGui::SameLine(390.0f);
                if (ImGui::RadioButton(tr(lang, "Fullscreen", "Tela Cheia", "Pantalla Completa"), av.startup_mode == 2)) av.startup_mode = 2;
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem(tr(lang, "Audio##Tab", "Áudio##Tab", "Audio##Tab"))) {
                ImGui::Spacing();
                ImGui::TextColored(theme.accent, "%s", tr(lang, "AUDIO SETTINGS", "CONFIGURAÇÕES DE ÁUDIO", "AJUSTES DE AUDIO"));
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::Checkbox(tr(lang, "Mute Audio", "Silenciar Áudio", "Silenciar Audio"), &av.mute);
                ImGui::SameLine(285.0f);
                ImGui::Checkbox(tr(lang, "Mute When Unfocused", "Silenciar em 2º Plano", "Silenciar sin Foco"), &av.mute_unfocused);
                ImGui::SliderInt("Volume (%)", &av.volume, 0, 200);
                ImGui::SliderInt(tr(lang, "Balance (%)", "Balanço (%)", "Balance (%)"), &av.balance, 0, 100);
                ImGui::Combo(tr(lang, "Frequency", "Frequência", "Frecuencia"), &av.freq_idx, kFreqLabels, IM_ARRAYSIZE(kFreqLabels));
                ImGui::SliderInt(tr(lang, "Latency (ms)", "Latência (ms)", "Latencia (ms)"), &av.latency, 0, 100);
                ImGui::Spacing();
                ImGui::Checkbox(tr(lang, "Synchronize Audio", "Sincronizar Áudio", "Sincronizar Audio"), &av.audio_blocking);
                ImGui::SameLine(285.0f);
                ImGui::Checkbox(tr(lang, "Dynamic Rate Control", "Controle Dinâmico de Taxa", "Control Dinámico de Tasa"), &av.audio_dynamic);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        // Voice Chat settings (devices + Push-to-Talk key)
        ImGui::Spacing();
        ImGui::TextColored(theme.accent, "%s", tr(lang, "VOICE CHAT", "CHAT DE VOZ", "CHAT DE VOZ"));
        ImGui::Separator();
        ImGui::Spacing();
        const char* def_lbl = tr(lang, "System Default", "Padrão do Sistema", "Predeterminado");
        const char* cur_in = state.profile.voice_input_device.empty() ? def_lbl : state.profile.voice_input_device.c_str();
        ImGui::SetNextItemWidth(340.0f);
        if (ImGui::BeginCombo(tr(lang, "Microphone##SetMic", "Microfone##SetMic", "Micrófono##SetMic"), cur_in)) {
            if (ImGui::Selectable(def_lbl, state.profile.voice_input_device.empty())) {
                state.profile.voice_input_device.clear();
            }
            for (const auto& d : cap_devs) {
                if (ImGui::Selectable(d.c_str(), state.profile.voice_input_device == d)) {
                    state.profile.voice_input_device = d;
                }
            }
            ImGui::EndCombo();
        }
        const char* cur_out = state.profile.voice_output_device.empty() ? def_lbl : state.profile.voice_output_device.c_str();
        ImGui::SetNextItemWidth(340.0f);
        if (ImGui::BeginCombo(tr(lang, "Output##SetOut", "Saída de Áudio##SetOut", "Salida de Audio##SetOut"), cur_out)) {
            if (ImGui::Selectable(def_lbl, state.profile.voice_output_device.empty())) {
                state.profile.voice_output_device.clear();
            }
            for (const auto& d : out_devs) {
                if (ImGui::Selectable(d.c_str(), state.profile.voice_output_device == d)) {
                    state.profile.voice_output_device = d;
                }
            }
            ImGui::EndCombo();
        }
        static constexpr struct { const char* label; int vk; } kPttKeys[] = {
            { "V", 'V' }, { "B", 'B' }, { "C", 'C' }, { "Q", 'Q' },
            { "F", 'F' }, { "G", 'G' }, { "Alt", 0x12 }, { "Shift", 0x10 }
        };
        const char* cur_ptt = "V";
        for (const auto& k : kPttKeys) {
            if (k.vk == state.profile.voice_ptt_vk) { cur_ptt = k.label; break; }
        }
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::BeginCombo(tr(lang, "Push-to-Talk Key##SetPtt", "Tecla PTT##SetPtt", "Tecla PTT##SetPtt"), cur_ptt)) {
            for (const auto& k : kPttKeys) {
                if (ImGui::Selectable(k.label, state.profile.voice_ptt_vk == k.vk)) {
                    state.profile.voice_ptt_vk = k.vk;
                }
            }
            ImGui::EndCombo();
        }

        ImGui::Spacing();
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
        if (ImGui::Button(tr(lang, "Save & Close##SetSave", "Salvar e Fechar##SetSave", "Guardar y Cerrar##SetSave"), ImVec2(150.0f, 34.0f))) {
            save_bsnes_av_settings(registry, av);
            if (callbacks.on_profile_saved) callbacks.on_profile_saved();
            loaded = false;
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        ImGui::SameLine();
        if (ImGui::Button(tr(lang, "Cancel##SetCancel", "Cancelar##SetCancel", "Cancelar##SetCancel"), ImVec2(100.0f, 34.0f))) {
            loaded = false;
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 165.0f);
        if (ImGui::Button(tr(lang, "Check Updates##SetUpd", "Buscar Atualizações##SetUpd", "Buscar Actualizaciones##SetUpd"), ImVec2(165.0f, 34.0f))) {
            loaded = false;
            if (updater && updater->state() != netcode::UpdateState::Checking &&
                updater->state() != netcode::UpdateState::Downloading) {
                updater->start_check(state.profile.server_host);
            }
            state.active_modal = ModalType::AutoUpdater;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else {
        loaded = false;
    }
    if (!open) {
        loaded = false;
        state.active_modal = ModalType::None;
    }
}

bool stepper_box(const char* id, int& value, int min_v, int max_v, const ThemePalette& theme);

void render_challenge_modal(LobbyState& state, const core::EmulatorRegistry& registry, const ThemePalette& theme, const ModalCallbacks& callbacks) {
    center_next_modal(640.0f, 668.0f);
    bool open = true;
    if (ImGui::BeginPopupModal(
            "Challenge Player##Modal2",
            &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
        )) {
        static std::string last_target;
        static int last_scanned_emu = -1;
        static int selected_rom_idx = -1;
        static std::vector<std::string> available_roms;

        if (last_target != state.challenge_draft.target_player_id) {
            last_target = state.challenge_draft.target_player_id;
            last_scanned_emu = -1;
            selected_rom_idx = -1;
        }

        // Look up opponent ping if available
        int opp_ping = 0;
        for (const auto& p : state.players) {
            if (p.id == state.challenge_draft.target_player_id || p.name == state.challenge_draft.target_player_name) {
                opp_ping = p.ping_ms;
                break;
            }
        }

        ImGui::TextColored(theme.accent, "%s", tr(state.profile.language_idx, "CHALLENGE PLAYER", "DESAFIAR JOGADOR", "DESAFIAR JUGADOR"));
        ImGui::Separator();
        ImGui::Spacing();

        // Opponent Info Card
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
        ImGui::BeginChild("##ChalOppCard", ImVec2(0.0f, 66.0f), true,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImGui::TextColored(theme.text, "%s", state.challenge_draft.target_player_name.c_str());
            const ImVec2 bars_pos = ImGui::GetCursorScreenPos();
            draw_connection_bars(ImGui::GetWindowDrawList(), ImVec2(bars_pos.x, bars_pos.y + 3.0f), opp_ping > 0 ? opp_ping : 999, theme);
            ImGui::Dummy(ImVec2(24.0f, ImGui::GetTextLineHeight()));
            ImGui::SameLine(0.0f, 6.0f);
            if (opp_ping > 0) {
                ImGui::TextColored(theme.sub, tr(state.profile.language_idx,
                    "Ping: %d ms   |   Ready for Match",
                    "Ping: %d ms   |   Pronto para Jogar",
                    "Ping: %d ms   |   Listo para Jugar"), opp_ping);
            } else {
                ImGui::TextColored(theme.sub, "%s", tr(state.profile.language_idx,
                    "Ping: -- ms   |   Ready for Match",
                    "Ping: -- ms   |   Pronto para Jogar",
                    "Ping: -- ms   |   Listo para Jugar"));
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        const auto& emus = registry.emulators();
        if (emus.empty()) {
            ImGui::TextColored(theme.red, "No emulators configured.");
        } else {
            state.challenge_draft.emulator_idx = std::clamp(
                state.challenge_draft.emulator_idx, 0, static_cast<int>(emus.size()) - 1);
            const auto& active_emu = emus[state.challenge_draft.emulator_idx];
            state.challenge_draft.emulator_id = active_emu.id;

            if (last_scanned_emu != state.challenge_draft.emulator_idx) {
                available_roms = registry.scan_roms(active_emu);
                last_scanned_emu = state.challenge_draft.emulator_idx;
                if (!available_roms.empty() && selected_rom_idx < 0) {
                    selected_rom_idx = 0;
                    state.challenge_draft.rom_path = available_roms[0];
                    state.challenge_draft.game_name = std::filesystem::path(available_roms[0]).filename().string();
                }
            }

            const int lang = state.profile.language_idx;
            ImGui::Spacing();
            if (state.channel_lobby_open && !state.channel_lobby_game.empty()) {
                state.challenge_draft.game_name = state.channel_lobby_game;
                state.challenge_draft.rom_path = state.channel_lobby_rom_path;
                const std::string locked_stem = std::filesystem::path(state.channel_lobby_game).stem().string();
                ImGui::TextColored(theme.sub, "%s", tr(lang, "GAME", "JOGO", "JUEGO"));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
                ImGui::BeginChild("##ChalLockedGameCard", ImVec2(0.0f, 52.0f), true,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                ImGui::TextColored(theme.accent, "%s", locked_stem.c_str());
                ImGui::TextColored(theme.muted, "%s", state.channel_lobby_game.c_str());
                ImGui::EndChild();
                ImGui::PopStyleColor();
            } else {
                ImGui::TextColored(theme.sub, tr(lang, "SELECT GAME (%zu ROMs)", "SELECIONAR JOGO (%zu ROMs)", "SELECCIONAR JUEGO (%zu ROMs)"), available_roms.size());
                ImGui::SameLine();
                if (ImGui::SmallButton(tr(lang, "Refresh##ChalRef", "Atualizar##ChalRef", "Actualizar##ChalRef"))) {
                    available_roms = registry.scan_roms(active_emu);
                    selected_rom_idx = -1;
                }

                ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.panel_bg);
                ImGui::BeginChild("##ChallengeGamesList", ImVec2(0.0f, 135.0f), true);
                if (available_roms.empty()) {
                    ImGui::TextColored(theme.muted, "No ROMs found in '%s'.",
                        active_emu.roms_dir.empty() ? "(ROMs folder not set)" : active_emu.roms_dir.c_str());
                } else {
                    for (int i = 0; i < static_cast<int>(available_roms.size()); ++i) {
                        const std::string fname = std::filesystem::path(available_roms[i]).filename().string();
                        if (ImGui::Selectable(fname.c_str(), selected_rom_idx == i)) {
                            selected_rom_idx = i;
                            state.challenge_draft.rom_path = available_roms[i];
                            state.challenge_draft.game_name = fname;
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                ImGui::SetNextItemWidth(-1.0f);
                input_text_string("##ChallengeGame", state.challenge_draft.game_name, 256);
            }

            ImGui::Spacing();
            {
                const float col_w = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.5f;
                ImGui::BeginGroup();
                ImGui::TextColored(theme.sub, "%s", tr(lang, "INPUT DELAY (FRAMES)", "ATRASO DE ENTRADA (FRAMES)", "RETRASO DE ENTRADA (FRAMES)"));
                stepper_box("##chal_delay_step", state.challenge_draft.delay_frames, 0, 7, theme);
                ImGui::EndGroup();

                const int max_ra = std::clamp(state.challenge_draft.delay_frames, 0, 3);
                state.challenge_draft.runahead_frames = std::clamp(state.challenge_draft.runahead_frames, 0, max_ra);

                ImGui::SameLine(0.0f, 12.0f);
                ImGui::BeginGroup();
                ImGui::TextColored(theme.sub, "%s", tr(lang, "RUN-AHEAD (MAX 3)", "RUN-AHEAD (MÁX 3)", "RUN-AHEAD (MÁX 3)"));
                if (max_ra == 0) ImGui::BeginDisabled();
                stepper_box("##chal_ra_step", state.challenge_draft.runahead_frames, 0, max_ra, theme);
                if (max_ra == 0) {
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("%s", tr(lang,
                            "Requires Input Delay > 0.",
                            "Requer Atraso de Entrada > 0.",
                            "Requiere Retraso de Entrada > 0."));
                    }
                }
                ImGui::EndGroup();
                (void)col_w;
            }

            ImGui::Spacing();
            ImGui::TextColored(theme.sub, "%s", tr(lang, "CONNECTION MODE", "MODO DE CONEXÃO", "MODO DE CONEXIÓN"));
            const float mode_w = (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f;
            const char* mode_titles[2] = {
                tr(lang, "DIRECT P2P", "P2P DIRETO", "P2P DIRECTO"),
                tr(lang, "CLOUD RELAY", "RELAY NA NUVEM", "RELAY EN LA NUBE")
            };
            const char* mode_subs[2]   = {
                tr(lang, "Direct UDP (Lowest Latency)", "UDP Direto (Menor Latência)", "UDP Directo (Menor Latencia)"),
                tr(lang, "Routed via US/BR Relay", "Roteado via Relay US/BR", "Enrutado vía Relay US/BR")
            };
            for (int m = 0; m < 2; ++m) {
                if (m > 0) ImGui::SameLine(0.0f, 10.0f);
                const bool is_sel = (state.challenge_draft.mode_idx == m);
                ImGui::PushID(100 + m);
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton("##ChalModeCard", ImVec2(mode_w, 54.0f))) {
                    state.challenge_draft.mode_idx = m;
                }
                const bool hov = ImGui::IsItemHovered();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(p0, ImVec2(p0.x + mode_w, p0.y + 54.0f),
                    is_sel ? to_imu32(theme.sel_bg) : (hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)), 8.0f);
                dl->AddRect(p0, ImVec2(p0.x + mode_w, p0.y + 54.0f),
                    is_sel ? to_imu32(theme.accent) : to_imu32(theme.border), 8.0f, 0, is_sel ? 2.0f : 1.0f);
                dl->AddText(ImVec2(p0.x + 12.0f, p0.y + 8.0f),
                    is_sel ? to_imu32(theme.accent) : to_imu32(theme.text), mode_titles[m]);
                dl->AddText(ImVec2(p0.x + 12.0f, p0.y + 30.0f), to_imu32(theme.sub), mode_subs[m]);
                ImGui::PopID();
            }
        }

        std::string chal_rom_err;
        bool chal_rom_ok = false;
        if (!emus.empty()) {
            const auto& active_emu = emus[state.challenge_draft.emulator_idx];
            const std::string& candidate = (!state.challenge_draft.rom_path.empty() &&
                std::filesystem::path(state.challenge_draft.rom_path).filename().string() == state.challenge_draft.game_name)
                ? state.challenge_draft.rom_path
                : state.challenge_draft.game_name;
            chal_rom_ok = registry.is_rom_compatible(active_emu, candidate, &chal_rom_err);
        }

        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 36.0f - (chal_rom_ok ? 34.0f : 58.0f));
        if (!chal_rom_ok && !chal_rom_err.empty()) {
            const std::string t_err = translate_rom_reason(state.profile.language_idx, chal_rom_err);
            ImGui::TextColored(theme.red, "%s", t_err.c_str());
        }
        ImGui::Separator();
        ImGui::Spacing();
        const int lang = state.profile.language_idx;
        const float avail_w = ImGui::GetContentRegionAvail().x;
        const bool can_send = !emus.empty() && !state.challenge_draft.game_name.empty() && chal_rom_ok;
        if (ImGui::Button(tr(lang, "Cancel##ChalCancel", "Cancelar##ChalCancel", "Cancelar##ChalCancel"), ImVec2(120.0f, 36.0f))) {
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(avail_w - 180.0f);
        if (!can_send) ImGui::BeginDisabled();
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
        if (ImGui::Button(tr(lang, "Send Challenge##ChalSend", "Enviar Desafio##ChalSend", "Enviar Desafío##ChalSend"), ImVec2(180.0f, 36.0f))) {
            if (!emus.empty()) {
                const auto& active_emu = emus[static_cast<size_t>(std::clamp(state.challenge_draft.emulator_idx, 0, static_cast<int>(emus.size()) - 1))];
                const std::string& candidate = !state.challenge_draft.rom_path.empty()
                    ? state.challenge_draft.rom_path
                    : state.challenge_draft.game_name;
                state.challenge_draft.rom_hash = registry.compute_rom_hash(active_emu, candidate);
            }
            if (callbacks.on_send_challenge) callbacks.on_send_challenge(state.challenge_draft);
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        if (!can_send) ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if (!open) {
        state.active_modal = ModalType::None;
    }
}

void render_incoming_challenge_modal(LobbyState& state, const core::EmulatorRegistry& registry, const ThemePalette& theme, const ModalCallbacks& callbacks) {
    const auto& inc_pre = state.incoming_challenge;
    std::string inc_rom_err;
    bool inc_rom_ok = false;
    if (const auto* emu = registry.find_by_id(inc_pre.emulator)) {
        inc_rom_ok = registry.is_rom_compatible(*emu, inc_pre.game, &inc_rom_err, inc_pre.rom_hash);
    } else {
        inc_rom_err = "Emulator '" + inc_pre.emulator + "' is not configured.";
    }
    center_next_modal(560.0f, inc_rom_ok ? 315.0f : 342.0f);
    bool open = true;
    if (ImGui::BeginPopupModal(
            "Incoming Challenge!##Modal3",
            &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
        )) {
        const auto& inc = state.incoming_challenge;
        const std::string stem = std::filesystem::path(inc.game).stem().string();
        const std::string game_label = stem.empty() ? inc.game : stem;

        ImGui::TextColored(theme.accent, "%s", tr(state.profile.language_idx, "INCOMING CHALLENGE", "DESAFIO RECEBIDO", "DESAFÍO RECIBIDO"));
        ImGui::Separator();
        ImGui::Spacing();

        // Challenger card
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
        ImGui::BeginChild("##IncChallengerCard", ImVec2(0.0f, 66.0f), true,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            const int lang = state.profile.language_idx;
            ImGui::TextColored(theme.text, "%s", inc.challenger_name.c_str());
            ImGui::TextColored(theme.green, tr(lang, "Challenged you to %s!", "Desafiou você em %s!", "¡Te desafió a %s!"), game_label.c_str());
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::Spacing();

        // 3-column Match Specifications Card
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
        ImGui::BeginChild("##IncSpecCard", ImVec2(0.0f, 74.0f), true,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            const ImVec2 p0 = ImGui::GetWindowPos();
            const float w = ImGui::GetWindowSize().x;
            const float h = ImGui::GetWindowSize().y;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 div_col = to_imu32(theme.border);
            dl->AddLine(ImVec2(p0.x + w * 0.48f, p0.y + 10.0f), ImVec2(p0.x + w * 0.48f, p0.y + h - 10.0f), div_col);
            dl->AddLine(ImVec2(p0.x + w * 0.74f, p0.y + 10.0f), ImVec2(p0.x + w * 0.74f, p0.y + h - 10.0f), div_col);

            ImGui::Columns(3, "##IncCols", false);
            ImGui::SetColumnWidth(0, w * 0.48f);
            ImGui::SetColumnWidth(1, w * 0.26f);
            ImGui::SetColumnWidth(2, w * 0.26f);

            const int lang = state.profile.language_idx;
            ImGui::TextColored(theme.sub, "%s", tr(lang, "GAME", "JOGO", "JUEGO"));
            ImGui::TextColored(theme.accent, "%s", game_label.c_str());
            ImGui::NextColumn();

            ImGui::TextColored(theme.sub, "%s", tr(lang, "DELAY", "ATRASO", "RETRASO"));
            ImGui::TextColored(theme.text, "%d %s", inc.delay_frames, inc.delay_frames == 1 ? "frame" : "frames");
            const int max_inc_ra = std::clamp(inc.delay_frames, 0, 3);
            state.incoming_challenge.runahead_frames = std::clamp(state.incoming_challenge.runahead_frames, 0, max_inc_ra);
            ImGui::Spacing();
            ImGui::TextColored(theme.sub, "%s", tr(lang, "RUN-AHEAD", "RUN-AHEAD", "RUN-AHEAD"));
            if (max_inc_ra == 0) ImGui::BeginDisabled();
            stepper_box("##inc_ra_step", state.incoming_challenge.runahead_frames, 0, max_inc_ra, theme);
            if (max_inc_ra == 0) ImGui::EndDisabled();
            ImGui::NextColumn();

            ImGui::TextColored(theme.sub, "%s", tr(lang, "CONNECTION", "CONEXÃO", "CONEXIÓN"));
            ImGui::TextColored(inc.mode == "RELAY" ? theme.text : theme.accent, "%s (%s)", inc.mode.c_str(), inc.format.c_str());
            ImGui::Columns(1);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 36.0f - (inc_rom_ok ? 34.0f : 58.0f));
        if (!inc_rom_ok && !inc_rom_err.empty()) {
            const std::string t_err = translate_rom_reason(state.profile.language_idx, inc_rom_err);
            ImGui::TextColored(theme.red, tr(state.profile.language_idx,
                "Cannot accept: %s",
                "Não é possível aceitar: %s",
                "No se puede aceptar: %s"), t_err.c_str());
        }
        ImGui::Separator();
        ImGui::Spacing();
        const int lang = state.profile.language_idx;
        const float avail_w = ImGui::GetContentRegionAvail().x;
        if (ImGui::Button(tr(lang, "Decline##IncDec", "Recusar##IncDec", "Rechazar##IncDec"), ImVec2(140.0f, 38.0f))) {
            if (callbacks.on_decline_challenge) callbacks.on_decline_challenge();
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(avail_w - 220.0f);
        if (!inc_rom_ok) ImGui::BeginDisabled();
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
        if (ImGui::Button(tr(lang, "Accept & Play##IncAcc", "Aceitar e Jogar##IncAcc", "Aceptar y Jugar##IncAcc"), ImVec2(220.0f, 38.0f))) {
            if (callbacks.on_accept_challenge) callbacks.on_accept_challenge(inc);
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        if (!inc_rom_ok) ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if (!open) {
        state.active_modal = ModalType::None;
    }
}

struct SnesControlDef {
    const char* name;
    const char* desc;
    const char* bml_key;
    const char* def_bind;
};

constexpr SnesControlDef kSnesControls[12] = {
    { "UP",     "D-Pad Up",                    "SuperFamicom/ControllerPort1/Gamepad/Up",     "KB/Up;PAD/0/HatY/Lo" },
    { "DOWN",   "D-Pad Down",                  "SuperFamicom/ControllerPort1/Gamepad/Down",   "KB/Down;PAD/0/HatY/Hi" },
    { "LEFT",   "D-Pad Left",                  "SuperFamicom/ControllerPort1/Gamepad/Left",   "KB/Left;PAD/0/HatX/Lo" },
    { "RIGHT",  "D-Pad Right",                 "SuperFamicom/ControllerPort1/Gamepad/Right",  "KB/Right;PAD/0/HatX/Hi" },
    { "SELECT", "Select / Mode",               "SuperFamicom/ControllerPort1/Gamepad/Select", "KB/Right Shift;PAD/0/Back" },
    { "START",  "Start / Pause",               "SuperFamicom/ControllerPort1/Gamepad/Start",  "KB/Return;PAD/0/Start" },
    { "B",      "Bottom Face (Jump)",          "SuperFamicom/ControllerPort1/Gamepad/B",      "KB/Z;PAD/0/A" },
    { "A",      "Right Face (Confirm)",        "SuperFamicom/ControllerPort1/Gamepad/A",      "KB/X;PAD/0/B" },
    { "Y",      "Left Face (Attack)",          "SuperFamicom/ControllerPort1/Gamepad/Y",      "KB/A;PAD/0/X" },
    { "X",      "Top Face (Special)",          "SuperFamicom/ControllerPort1/Gamepad/X",      "KB/S;PAD/0/Y" },
    { "L",      "Left Shoulder",               "SuperFamicom/ControllerPort1/Gamepad/L",      "KB/Q;PAD/0/LeftShoulder" },
    { "R",      "Right Shoulder",              "SuperFamicom/ControllerPort1/Gamepad/R",      "KB/W;PAD/0/RightShoulder" }
};

std::string imgui_key_to_bsnes_binding(ImGuiKey key) {
    switch (key) {
        case ImGuiKey_UpArrow:    return "KB/Up";
        case ImGuiKey_DownArrow:  return "KB/Down";
        case ImGuiKey_LeftArrow:  return "KB/Left";
        case ImGuiKey_RightArrow: return "KB/Right";
        case ImGuiKey_Enter:
        case ImGuiKey_KeypadEnter:return "KB/Return";
        case ImGuiKey_Space:      return "KB/Spacebar";
        case ImGuiKey_LeftShift:  return "KB/Left Shift";
        case ImGuiKey_RightShift: return "KB/Right Shift";
        case ImGuiKey_LeftCtrl:   return "KB/Left Control";
        case ImGuiKey_RightCtrl:  return "KB/Right Control";
        case ImGuiKey_LeftAlt:    return "KB/Left Alt";
        case ImGuiKey_RightAlt:   return "KB/Right Alt";
        case ImGuiKey_Tab:        return "KB/Tab";
        case ImGuiKey_Comma:      return "KB/Comma";
        case ImGuiKey_Period:     return "KB/Period";
        case ImGuiKey_Slash:      return "KB/Slash";
        case ImGuiKey_Semicolon:  return "KB/Semicolon";
        case ImGuiKey_Apostrophe: return "KB/Apostrophe";
        case ImGuiKey_LeftBracket:return "KB/Left Bracket";
        case ImGuiKey_RightBracket:return "KB/Right Bracket";
        case ImGuiKey_KeypadDecimal: return "KB/Point";
        case ImGuiKey_KeypadDivide:  return "KB/Divide";
        case ImGuiKey_KeypadMultiply:return "KB/Multiply";
        case ImGuiKey_KeypadSubtract:return "KB/Subtract";
        case ImGuiKey_KeypadAdd:     return "KB/Add";
        case ImGuiKey_GamepadFaceDown:  return "PAD/0/A";
        case ImGuiKey_GamepadFaceRight: return "PAD/0/B";
        case ImGuiKey_GamepadFaceLeft:  return "PAD/0/X";
        case ImGuiKey_GamepadFaceUp:    return "PAD/0/Y";
        case ImGuiKey_GamepadL1:        return "PAD/0/LeftShoulder";
        case ImGuiKey_GamepadR1:        return "PAD/0/RightShoulder";
        case ImGuiKey_GamepadL2:        return "PAD/0/LeftTrigger/Hi";
        case ImGuiKey_GamepadR2:        return "PAD/0/RightTrigger/Hi";
        case ImGuiKey_GamepadBack:      return "PAD/0/Back";
        case ImGuiKey_GamepadStart:     return "PAD/0/Start";
        case ImGuiKey_GamepadDpadUp:    return "PAD/0/HatY/Lo";
        case ImGuiKey_GamepadDpadDown:  return "PAD/0/HatY/Hi";
        case ImGuiKey_GamepadDpadLeft:  return "PAD/0/HatX/Lo";
        case ImGuiKey_GamepadDpadRight: return "PAD/0/HatX/Hi";
        case ImGuiKey_GamepadLStickUp:   return "PAD/0/LeftThumbY/Lo";
        case ImGuiKey_GamepadLStickDown: return "PAD/0/LeftThumbY/Hi";
        case ImGuiKey_GamepadLStickLeft: return "PAD/0/LeftThumbX/Lo";
        case ImGuiKey_GamepadLStickRight:return "PAD/0/LeftThumbX/Hi";
        default: break;
    }
    if (key >= ImGuiKey_A && key <= ImGuiKey_Z) {
        char ch = static_cast<char>('A' + (key - ImGuiKey_A));
        return std::string("KB/") + ch;
    }
    if (key >= ImGuiKey_0 && key <= ImGuiKey_9) {
        char ch = static_cast<char>('0' + (key - ImGuiKey_0));
        return std::string("KB/Num") + ch;
    }
    if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9) {
        char ch = static_cast<char>('0' + (key - ImGuiKey_Keypad0));
        return std::string("KB/Keypad") + ch;
    }
    return "";
}

std::string format_single_snes_binding(const std::string& token) {
    if (token.empty()) return "";
    // Decode bsnes rawinput keyboard references like "0x1/0/77"
    if (token.rfind("0x1/0/", 0) == 0) {
        static constexpr const char* kRawKeys[] = {
            "Escape", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
            "PrintScreen", "ScrollLock", "Tilde",
            "Num1", "Num2", "Num3", "Num4", "Num5", "Num6", "Num7", "Num8", "Num9", "Num0",
            "Dash", "Equal", "Backspace",
            "Insert", "Delete", "Home", "End", "PageUp", "PageDown",
            "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
            "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
            "LeftBracket", "RightBracket", "Backslash", "Semicolon", "Apostrophe", "Comma", "Period", "Slash",
            "Keypad1", "Keypad2", "Keypad3", "Keypad4", "Keypad5", "Keypad6", "Keypad7", "Keypad8", "Keypad9", "Keypad0",
            "Point", "Enter", "Add", "Subtract", "Multiply", "Divide", "CapsLock",
            "Up", "Down", "Left", "Right", "Tab", "Return", "Spacebar",
            "LeftShift", "RightShift", "LeftControl", "RightControl", "LeftAlt", "RightAlt", "LeftSuper", "RightSuper", "Menu"
        };
        try {
            const int idx = std::stoi(token.substr(6));
            if (idx >= 0 && idx < static_cast<int>(IM_ARRAYSIZE(kRawKeys))) {
                return kRawKeys[idx];
            }
        } catch (...) {}
    }

    std::string out = token;
    auto replace_prefix = [&](const std::string& from, const std::string& to) {
        size_t pos = 0;
        while ((pos = out.find(from, pos)) != std::string::npos) {
            out.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replace_prefix("KB/", "");
    replace_prefix("PAD/0/", "Pad ");
    replace_prefix("HatY/Lo", "DPad Up");
    replace_prefix("HatY/Hi", "DPad Down");
    replace_prefix("HatX/Lo", "DPad Left");
    replace_prefix("HatX/Hi", "DPad Right");
    replace_prefix("LeftShoulder", "LB");
    replace_prefix("RightShoulder", "RB");
    return out;
}

std::string format_snes_binding_label(const std::string& raw) {
    if (raw.empty()) return "None";
    std::string result;
    std::stringstream ss(raw);
    std::string part;
    while (std::getline(ss, part, ';')) {
        const std::string fmt = format_single_snes_binding(part);
        if (fmt.empty()) continue;
        if (!result.empty()) result += " / ";
        result += fmt;
    }
    return result.empty() ? "None" : result;
}

void load_snes_controls(const core::EmulatorRegistry& registry, std::array<std::string, 12>& bindings) {
    for (int i = 0; i < 12; ++i) {
        bindings[i] = kSnesControls[i].def_bind;
    }
    const auto path = find_bsnes_settings_bml(registry, false);
    const auto lines = read_bml_lines(path);
    for (int i = 0; i < 12; ++i) {
        const std::string val = get_bml_path(lines, kSnesControls[i].bml_key);
        if (!val.empty()) {
            bindings[i] = val;
        }
    }
}

void save_snes_controls(const core::EmulatorRegistry& registry, const std::array<std::string, 12>& bindings) {
    const auto path = find_bsnes_settings_bml(registry, true);
    auto lines = read_bml_lines(path);
    set_bml_path(lines, "SuperFamicom/ControllerPort1", "Gamepad");
    for (int i = 0; i < 12; ++i) {
        set_bml_path(lines, kSnesControls[i].bml_key, bindings[i]);
    }
    write_bml_lines(path, lines);
}

void render_controller_modal(LobbyState& state, const core::EmulatorRegistry& registry, const ThemePalette& theme) {
    static bool loaded = false;
    static std::array<std::string, 12> bindings;
    static int selected_idx = 0;
    static int polling_idx = -1;

    center_next_modal(920.0f, 675.0f);
    bool open = true;
    if (ImGui::BeginPopupModal(
            "Controller / Input Config##Modal4",
            &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
        )) {
        if (!loaded) {
            load_snes_controls(registry, bindings);
            polling_idx = -1;
            loaded = true;
        }

        // Capture key / gamepad input while polling
        if (polling_idx >= 0 && polling_idx < 12) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                polling_idx = -1;
            } else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) {
                bindings[polling_idx].clear();
                polling_idx = -1;
            } else {
                for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
                    const ImGuiKey ik = static_cast<ImGuiKey>(k);
                    if (ik == ImGuiKey_MouseLeft || ik == ImGuiKey_MouseRight || ik == ImGuiKey_MouseMiddle) continue;
                    if (ImGui::IsKeyPressed(ik, false)) {
                        const std::string mapped = imgui_key_to_bsnes_binding(ik);
                        if (!mapped.empty()) {
                            bindings[polling_idx] = mapped;
                            polling_idx = -1;
                            break;
                        }
                    }
                }
            }
        }

        const int lang = state.profile.language_idx;
        ImGui::TextColored(theme.accent, "%s", tr(lang, "CONTROLLER CONFIGURATION (SUPER NINTENDO)", "CONFIGURAÇÃO DE CONTROLE (SUPER NINTENDO)", "CONFIGURACIÓN DE MANDO (SUPER NINTENDO)"));
        ImGui::SameLine();
        ImGui::TextColored(theme.sub, "%s", tr(lang, "- PLAYER 1 SNES GAMEPAD", "- CONTROLE SNES JOGADOR 1", "- MANDO SNES JUGADOR 1"));
        ImGui::Separator();
        ImGui::Spacing();

        const float card_w = (ImGui::GetContentRegionAvail().x - 14.0f) * 0.5f;
        const float card_h = 460.0f;

        auto draw_group_card = [&](const char* id, const char* title, int start_idx) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, theme.card_bg);
            ImGui::BeginChild(
                id,
                ImVec2(card_w, card_h),
                true,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
            );
            ImGui::TextColored(theme.accent, "%s", title);
            ImGui::Separator();
            ImGui::Spacing();

            for (int row = 0; row < 6; ++row) {
                const int i = start_idx + row;
                const auto& def = kSnesControls[i];
                const bool is_pol = (polling_idx == i);
                const bool is_sel = (selected_idx == i);

                ImGui::PushID(i);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, is_sel ? theme.sel_bg : theme.panel_bg);
                ImGui::BeginChild("##CtrlRow", ImVec2(0.0f, 54.0f), true,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                {
                    const float rw = ImGui::GetWindowSize().x;
                    const float pad_x = ImGui::GetStyle().WindowPadding.x;
                    const float pill_w = 166.0f;
                    const float pill_h = 34.0f;

                    ImGui::SetCursorPos(ImVec2(pad_x, 6.0f));
                    ImGui::TextColored(theme.text, "%s", def.name);
                    ImGui::SetCursorPos(ImVec2(pad_x, 28.0f));
                    ImGui::TextColored(theme.sub, "%s", def.desc);

                    ImGui::SetCursorPos(ImVec2(rw - pad_x - pill_w, (54.0f - pill_h) * 0.5f));
                    if (is_pol) {
                        ImGui::PushStyleColor(ImGuiCol_Button, theme.accent);
                        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 16, 24, 255));
                        ImGui::Button(tr(state.profile.language_idx, "PRESS KEY...", "PRESSIONE TECLA...", "PULSA TECLA..."), ImVec2(pill_w, pill_h));
                        ImGui::PopStyleColor(2);
                    } else {
                        const std::string label = format_snes_binding_label(bindings[i]);
                        if (ImGui::Button(label.c_str(), ImVec2(pill_w, pill_h))) {
                            selected_idx = i;
                            polling_idx = i;
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
        };

        draw_group_card("##CtrlLeft", tr(lang, "DIRECTIONS & SYSTEM", "DIRECIONAIS E SISTEMA", "DIRECCIONES Y SISTEMA"), 0);
        ImGui::SameLine(0.0f, 14.0f);
        draw_group_card("##CtrlRight", tr(lang, "SNES ACTIONS", "AÇÕES SNES", "ACCIONES SNES"), 6);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextColored(theme.sub, "%s", tr(lang,
            "Click a key pill to rebind (Keyboard or Gamepad). Del/Backspace clears. Esc cancels.",
            "Clique em uma tecla para remapear (Teclado ou Controle). Del/Backspace limpa. Esc cancela.",
            "Haz clic en una tecla para reasignar (Teclado o Mando). Supr/Retroceso borra. Esc cancela."));
        ImGui::Spacing();

        if (ImGui::Button(tr(lang, "Reset Defaults##CtrlReset", "Restaurar Padrões##CtrlReset", "Restablecer##CtrlReset"), ImVec2(140.0f, 34.0f))) {
            for (int i = 0; i < 12; ++i) bindings[i] = kSnesControls[i].def_bind;
            polling_idx = -1;
        }
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 258.0f);
        if (ImGui::Button(tr(lang, "Cancel##CtrlCancel", "Cancelar##CtrlCancel", "Cancelar##CtrlCancel"), ImVec2(100.0f, 34.0f))) {
            loaded = false;
            polling_idx = -1;
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
        if (ImGui::Button(tr(lang, "Save & Close##CtrlSave", "Salvar e Fechar##CtrlSave", "Guardar y Cerrar##CtrlSave"), ImVec2(150.0f, 34.0f))) {
            save_snes_controls(registry, bindings);
            loaded = false;
            polling_idx = -1;
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    } else {
        loaded = false;
        polling_idx = -1;
    }
    if (!open) {
        loaded = false;
        polling_idx = -1;
        state.active_modal = ModalType::None;
    }
}

void render_profile_modal(LobbyState& state, const TextureAtlas& /*atlas*/, const ThemePalette& theme, const ModalCallbacks& callbacks) {
    const int lang = state.profile.language_idx;
    center_next_modal(520.0f, 340.0f);
    bool open = true;
    if (ImGui::BeginPopupModal(tr(lang, "Player Profile###Modal5", "Perfil do Jogador###Modal5", "Perfil del Jugador###Modal5"), &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::TextColored(theme.accent, "%s", tr(lang, "PLAYER PROFILE & APPEARANCE", "PERFIL E APARÊNCIA DO JOGADOR", "PERFIL Y APARIENCIA DEL JUGADOR"));
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::Checkbox(tr(lang, "Available (Ready to Play)", "Disponível (Pronto para Jogar)", "Disponible (Listo para Jugar)"), &state.profile.available);
        ImGui::SameLine(280.0f);
        ImGui::Checkbox(tr(lang, "CHALLENGE SOUND", "SOM DE DESAFIO", "SONIDO DE DESAFÍO"), &state.profile.challenge_sound);

        char nick_buf[17];
        std::snprintf(nick_buf, sizeof(nick_buf), "%s", state.profile.nickname.c_str());
        if (ImGui::InputText(tr(lang, "Nickname (max 16)", "Apelido (máx 16)", "Apodo (máx 16)"), nick_buf, sizeof(nick_buf))) {
            state.profile.nickname = nick_buf;
            for (auto& p : state.players) {
                if (p.is_self) {
                    p.name = state.profile.nickname;
                    break;
                }
            }
        }
        for (auto& p : state.players) {
            if (p.is_self) {
                p.status = state.profile.available ? PlayerStatus::Available : PlayerStatus::Away;
                p.avatar_idx = state.profile.avatar_idx;
                break;
            }
        }

        ImGui::Spacing();
        ImGui::TextColored(theme.sub, "%s", tr(lang, "THEME", "TEMA", "TEMA"));
        ImGui::Spacing();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const auto& themes = get_all_themes();
        static constexpr const char* kShortThemeNames[6] = { "Dark", "Teal", "Armor", "Crimson", "Light", "Steel" };
        const float sq = 54.0f;
        const float sq_gap = 10.0f;
        for (int i = 0; i < 6; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, sq_gap);
            ImGui::PushID(100 + i);
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##theme_swatch", ImVec2(sq, sq))) {
                state.profile.theme_idx = i;
                if (callbacks.on_theme_changed) callbacks.on_theme_changed(i);
            }
            const bool hov = ImGui::IsItemHovered();
            const bool sel = (state.profile.theme_idx == i);
            dl->AddRectFilled(p0, ImVec2(p0.x + sq, p0.y + sq), to_imu32(themes[i].bg), 7.0f);
            dl->AddRectFilled(
                ImVec2(p0.x + 12.0f, p0.y + 12.0f),
                ImVec2(p0.x + sq - 12.0f, p0.y + sq - 12.0f),
                to_imu32(themes[i].accent),
                5.0f
            );
            dl->AddRect(
                p0,
                ImVec2(p0.x + sq, p0.y + sq),
                sel ? to_imu32(theme.accent) : (hov ? to_imu32(theme.text) : to_imu32(themes[i].border)),
                7.0f,
                0,
                sel ? 2.5f : 1.0f
            );
            if (hov) {
                ImGui::SetTooltip("%s (%s)", kShortThemeNames[i], themes[i].display_name);
            }
            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::EndChild();
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button(tr(lang, "Done##ProfDone", "Concluir##ProfDone", "Listo##ProfDone"), ImVec2(120.0f, 34.0f))) {
            if (callbacks.on_profile_saved) callbacks.on_profile_saved();
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!open) {
        if (callbacks.on_profile_saved) callbacks.on_profile_saved();
        state.active_modal = ModalType::None;
    }
}

void render_updater_modal(LobbyState& state, const ThemePalette& theme, netcode::AutoUpdater* updater, const ModalCallbacks& callbacks) {
    center_next_modal(520.0f, 335.0f);
    const bool mandatory = updater && (
        updater->state() == netcode::UpdateState::Available ||
        updater->state() == netcode::UpdateState::Downloading ||
        updater->state() == netcode::UpdateState::ReadyToRestart
    );
    bool open = true;
    const int lang = state.profile.language_idx;
    if (ImGui::BeginPopupModal("Auto-Updater##Modal6", mandatory ? nullptr : &open,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::TextColored(theme.accent, "%s", tr(lang, "CLIENT AUTO-UPDATER", "ATUALIZADOR DO CLIENTE", "ACTUALIZADOR DEL CLIENTE"));
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::Text("%s: v%s (rev %d)", tr(lang, "Current Version", "Versão Atual", "Versión Actual"), ROLLBACK_CLIENT_APP_VERSION, ROLLBACK_CLIENT_BUILD_REV);

        if (!updater) {
            ImGui::TextColored(theme.sub, "%s", tr(lang, "Updater service unavailable.", "Serviço de atualização indisponível.", "Servicio de actualización no disponible."));
        } else {
            const std::string lsha = updater->local_sha256();
            if (!lsha.empty()) {
                ImGui::TextColored(theme.sub, "SHA-256 %s: %s...", tr(lang, "local", "local", "local"), lsha.substr(0, 16).c_str());
            }
            ImGui::Spacing();

            const auto st = updater->state();
            if (st == netcode::UpdateState::Idle) {
                updater->start_check(state.profile.server_host);
            }

            if (st == netcode::UpdateState::Checking) {
                ImGui::TextColored(theme.accent, tr(lang, "Checking server (%s) for updates...", "Verificando atualizações no servidor (%s)...", "Buscando actualizaciones en el servidor (%s)..."), state.profile.server_host.c_str());
            } else if (st == netcode::UpdateState::UpToDate) {
                ImGui::TextColored(theme.green, tr(lang, "You are up to date (v%s, SHA-256 verified).", "Você já está atualizado (v%s, SHA-256 verificado).", "Ya estás actualizado (v%s, SHA-256 verificado)."), ROLLBACK_CLIENT_APP_VERSION);
            } else if (st == netcode::UpdateState::Available) {
                ImGui::TextColored(theme.green, tr(lang, "New version available: v%s", "Nova versão disponível: v%s", "Nueva versión disponible: v%s"), updater->remote_version().c_str());
                const std::string rsha = updater->remote_sha256();
                if (!rsha.empty()) {
                    ImGui::TextColored(theme.sub, "SHA-256 %s: %s...", tr(lang, "remote", "remoto", "remoto"), rsha.substr(0, 16).c_str());
                }
                const uint64_t sz = updater->expected_size();
                if (sz > 0) {
                    ImGui::TextColored(theme.sub, tr(lang, "Package Size: %.2f MB", "Tamanho do Pacote: %.2f MB", "Tamaño del Paquete: %.2f MB"), static_cast<double>(sz) / (1024.0 * 1024.0));
                }
            } else if (st == netcode::UpdateState::Downloading) {
                ImGui::TextColored(theme.accent, "%s", tr(lang, "Downloading and verifying update package...", "Baixando e verificando pacote de atualização...", "Descargando y verificando paquete de actualización..."));
            } else if (st == netcode::UpdateState::ReadyToRestart) {
                ImGui::TextColored(theme.green, "%s", tr(lang, "Update ready! Launching installer and restarting...", "Atualização pronta! Abrindo instalador e reiniciando...", "¡Actualización lista! Iniciando instalador y reiniciando..."));
            } else if (st == netcode::UpdateState::Error) {
                ImGui::TextColored(theme.red, tr(lang, "Update check failed: %s", "Falha ao verificar atualização: %s", "Error al verificar actualización: %s"), updater->error_message().c_str());
            }

            ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 34.0f - 34.0f);
            ImGui::Separator();
            ImGui::Spacing();

            if (st == netcode::UpdateState::Available) {
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
                if (ImGui::Button(tr(lang, "Update Now##UpdNow", "Atualizar Agora##UpdNow", "Actualizar Ahora##UpdNow"), ImVec2(150.0f, 34.0f))) {
                    updater->start_download(state.profile.server_host);
                }
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar();
                ImGui::SameLine();
                if (ImGui::Button(tr(lang, "No##UpdNo", "Não##UpdNo", "No##UpdNo"), ImVec2(100.0f, 34.0f))) {
                    if (callbacks.on_exit_app) callbacks.on_exit_app();
                }
            } else {
                if (st != netcode::UpdateState::Checking && st != netcode::UpdateState::Downloading) {
                    if (ImGui::Button(tr(lang, "Check Again##UpdChk", "Verificar Novamente##UpdChk", "Verificar de Nuevo##UpdChk"), ImVec2(150.0f, 34.0f))) {
                        updater->start_check(state.profile.server_host);
                    }
                    ImGui::SameLine();
                }
                if (ImGui::Button(tr(lang, "Close##UpdCls", "Fechar##UpdCls", "Cerrar##UpdCls"), ImVec2(110.0f, 34.0f))) {
                    state.active_modal = ModalType::None;
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::EndPopup();
    }
    if (!mandatory && !open) {
        state.active_modal = ModalType::None;
    }
}

void scan_local_replays(std::vector<ReplayEntry>& out) {
    out.clear();
    const auto rep_dir = core::speedruns_file_path().parent_path() / "replays";
    std::error_code ec;
    if (!std::filesystem::exists(rep_dir, ec)) return;
    for (const auto& entry : std::filesystem::directory_iterator(rep_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() != ".sbrep") continue;
        std::ifstream ifs(entry.path(), std::ios::binary);
        if (!ifs.is_open()) continue;
        char magic[8] = {};
        ifs.read(magic, 8);
        if (ifs.gcount() != 8 || std::memcmp(magic, "SBREP1\0\0", 8) != 0) continue;
        uint32_t hlen = 0;
        ifs.read(reinterpret_cast<char*>(&hlen), 4);
        if (ifs.gcount() != 4 || hlen == 0 || hlen > 65536) continue;
        std::string hjson(hlen, '\0');
        ifs.read(hjson.data(), hlen);
        if (static_cast<uint32_t>(ifs.gcount()) != hlen) continue;
        uint32_t slen = 0;
        ifs.read(reinterpret_cast<char*>(&slen), 4);
        if (ifs.gcount() != 4) continue;
        const auto fsz = std::filesystem::file_size(entry.path(), ec);
        const uint64_t data_off = 16ULL + hlen + slen;
        const uint32_t total_frames = (!ec && fsz > data_off) ? static_cast<uint32_t>((fsz - data_off) / 4ULL) : 0;
        try {
            const auto j = nlohmann::json::parse(hjson);
            ReplayEntry r;
            r.id = entry.path().stem().string();
            r.file_path = entry.path().string();
            r.game = j.value("game", std::string("SNES"));
            r.p1_name = j.value("p1", std::string("P1"));
            r.p2_name = j.value("p2", std::string("P2"));
            r.timestamp = j.value("ts", std::string(""));
            r.emulator = "bsnes";
            r.total_frames = total_frames;
            out.push_back(std::move(r));
        } catch (...) {
        }
    }
    std::sort(out.begin(), out.end(), [](const ReplayEntry& a, const ReplayEntry& b) {
        return a.id > b.id;
    });
}

struct CommunityReplaysClient {
    std::mutex mtx;
    std::atomic<bool> busy{false};
    bool fetched = false;
    std::vector<ReplayEntry> items;
    std::string status_msg;
    bool status_is_err = false;
    bool has_pending_play = false;
    ReplayEntry pending_play;
};

CommunityReplaysClient& community_replays() {
    static CommunityReplaysClient s;
    return s;
}

std::string sanitize_replay_id(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char ch : raw) {
        if (std::isalnum(ch) || ch == '.' || ch == '_' || ch == '-') {
            out.push_back(static_cast<char>(ch));
        }
        if (out.size() >= 96) break;
    }
    return out;
}

bool http_replay_request(
    const std::string& host,
    int port,
    const std::string& method,
    const std::string& path,
    const std::string& req_body,
    std::string& out_body,
    int timeout_ms = 12000
) {
#ifdef _WIN32
    out_body.clear();
    if (host.empty()) return false;
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return false;
    }
    SOCKET sock = INVALID_SOCKET;
    for (struct addrinfo* p = res; p; p = p->ai_next) {
        sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock == INVALID_SOCKET) continue;
        DWORD tv = static_cast<DWORD>(timeout_ms);
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        if (connect(sock, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) {
            break;
        }
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    if (sock == INVALID_SOCKET) return false;

    std::string req = method + " " + path + " HTTP/1.1\r\n"
        "Host: " + host + "\r\n"
        "Connection: close\r\n";
    if (!req_body.empty()) {
        req += "Content-Type: application/octet-stream\r\n";
        req += "Content-Length: " + std::to_string(req_body.size()) + "\r\n";
    }
    req += "\r\n";

    auto send_all = [&](const char* data, size_t len) -> bool {
        size_t sent = 0;
        while (sent < len) {
            const int n = send(sock, data + sent, static_cast<int>(std::min<size_t>(len - sent, 65536)), 0);
            if (n <= 0) return false;
            sent += static_cast<size_t>(n);
        }
        return true;
    };

    if (!send_all(req.data(), req.size()) || (!req_body.empty() && !send_all(req_body.data(), req_body.size()))) {
        closesocket(sock);
        return false;
    }

    std::string resp;
    char buf[16384];
    for (;;) {
        const int n = recv(sock, buf, sizeof(buf), 0);
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
        if (resp.size() > 16u * 1024u * 1024u) {
            closesocket(sock);
            return false;
        }
    }
    closesocket(sock);

    const size_t hdr_end = resp.find("\r\n\r\n");
    if (hdr_end == std::string::npos) return false;
    const std::string status_line = resp.substr(0, resp.find("\r\n"));
    if (status_line.find(" 200 ") == std::string::npos) return false;
    out_body = resp.substr(hdr_end + 4);
    return true;
#else
    (void)host; (void)port; (void)method; (void)path; (void)req_body; (void)out_body; (void)timeout_ms;
    return false;
#endif
}

void start_fetch_community_replays(const std::string& host, int lang) {
    auto& cr = community_replays();
    if (cr.busy.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(cr.mtx);
        cr.status_msg = tr(lang, "Loading community replays...", "Carregando replays da comunidade...", "Cargando replays de la comunidad...");
        cr.status_is_err = false;
    }
    std::thread([host, lang]() {
        auto& st = community_replays();
        std::string body;
        std::vector<ReplayEntry> parsed;
        const bool ok = http_replay_request(host, 7078, "GET", "/api/replays/list", "", body, 8000);
        if (ok) {
            try {
                const auto j = nlohmann::json::parse(body);
                if (j.is_array()) {
                    for (const auto& item : j) {
                        ReplayEntry r;
                        r.id = item.value("id", std::string(""));
                        if (r.id.empty()) continue;
                        r.game = item.value("game", std::string("SNES"));
                        r.p1_name = item.value("p1", std::string("P1"));
                        r.p2_name = item.value("p2", std::string("P2"));
                        r.timestamp = item.value("ts", std::string(""));
                        r.total_frames = item.value("total_frames", 0u);
                        r.emulator = "bsnes";
                        parsed.push_back(std::move(r));
                    }
                }
            } catch (...) {
            }
        }
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            st.fetched = true;
            if (ok) {
                st.items = std::move(parsed);
                st.status_msg.clear();
                st.status_is_err = false;
            } else {
                st.status_msg = tr(lang, "Could not reach community replay server.", "Não foi possível carregar os replays do servidor.", "No se pudo conectar al servidor de replays.");
                st.status_is_err = true;
            }
        }
        st.busy.store(false);
    }).detach();
}

void start_upload_replay(const std::string& host, const ReplayEntry& rep, int lang) {
    auto& cr = community_replays();
    if (cr.busy.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(cr.mtx);
        cr.status_msg = tr(lang, "Publishing replay to community...", "Publicando replay para a comunidade...", "Publicando replay para la comunidad...");
        cr.status_is_err = false;
    }
    std::thread([host, rep, lang]() {
        auto& st = community_replays();
        std::string data;
        {
            std::ifstream ifs(rep.file_path, std::ios::binary);
            if (ifs.is_open()) {
                ifs.seekg(0, std::ios::end);
                const std::streamoff sz = ifs.tellg();
                ifs.seekg(0, std::ios::beg);
                if (sz >= 16 && sz <= 15 * 1024 * 1024) {
                    data.resize(static_cast<size_t>(sz));
                    ifs.read(data.data(), sz);
                }
            }
        }
        std::string resp;
        bool ok = false;
        if (!data.empty()) {
            const std::string safe_id = sanitize_replay_id(rep.id);
            ok = http_replay_request(host, 7078, "POST", "/api/replays/upload?name=" + safe_id, data, resp, 20000);
        }
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            if (ok) {
                st.status_msg = tr(lang, "Published! Everyone can watch it in the Community tab.", "Publicado! Todo mundo pode assistir na aba Comunidade.", "¡Publicado! Todos pueden verlo en la pestaña Comunidad.");
                st.status_is_err = false;
                st.fetched = false; // refresh community list next time
            } else {
                st.status_msg = tr(lang, "Failed to publish replay (check server or size > 15MB).", "Falha ao publicar replay (verifique servidor ou limite de 15MB).", "Error al publicar replay (revisa servidor o límite de 15MB).");
                st.status_is_err = true;
            }
        }
        st.busy.store(false);
    }).detach();
}

void start_download_and_play_replay(const std::string& host, const ReplayEntry& rep, int lang) {
    auto& cr = community_replays();
    const auto rep_dir = core::speedruns_file_path().parent_path() / "replays";
    const std::string safe_id = sanitize_replay_id(rep.id);
    const auto local_path = rep_dir / (safe_id + ".sbrep");
    std::error_code ec;
    if (std::filesystem::exists(local_path, ec) && std::filesystem::file_size(local_path, ec) >= 16) {
        ReplayEntry ready = rep;
        ready.file_path = local_path.string();
        std::lock_guard<std::mutex> lk(cr.mtx);
        cr.pending_play = std::move(ready);
        cr.has_pending_play = true;
        return;
    }
    if (cr.busy.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(cr.mtx);
        cr.status_msg = tr(lang, "Downloading replay...", "Baixando replay...", "Descargando replay...");
        cr.status_is_err = false;
    }
    std::thread([host, rep, safe_id, rep_dir, local_path, lang]() {
        auto& st = community_replays();
        std::string body;
        const bool ok = http_replay_request(host, 7078, "GET", "/api/replays/download?id=" + safe_id, "", body, 20000) &&
                        body.size() >= 16 && std::memcmp(body.data(), "SBREP1\0\0", 8) == 0;
        if (ok) {
            std::error_code mk_ec;
            std::filesystem::create_directories(rep_dir, mk_ec);
            std::ofstream ofs(local_path, std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
                ofs.close();
                ReplayEntry ready = rep;
                ready.file_path = local_path.string();
                std::lock_guard<std::mutex> lk(st.mtx);
                st.pending_play = std::move(ready);
                st.has_pending_play = true;
                st.status_msg.clear();
                st.status_is_err = false;
                st.busy.store(false);
                return;
            }
        }
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            st.status_msg = tr(lang, "Failed to download replay.", "Falha ao baixar o replay.", "Error al descargar el replay.");
            st.status_is_err = true;
        }
        st.busy.store(false);
    }).detach();
}

void render_replays_modal(LobbyState& state, const ThemePalette& theme, const ModalCallbacks& callbacks) {
    static bool scanned = false;
    static char rep_filter[128] = {};
    center_next_modal(780.0f, 500.0f);
    bool open = true;
    const int lang = state.profile.language_idx;
    if (ImGui::BeginPopupModal(tr(lang, "Replays Browser###Modal7", "Replays###Modal7", "Replays###Modal7"), &open, ImGuiWindowFlags_NoResize)) {
        auto& cr = community_replays();
        if (!scanned) {
            scan_local_replays(state.replays);
            scanned = true;
        }

        // Dispatch completed async download-to-play on the UI thread
        ReplayEntry ready_to_play;
        bool should_play = false;
        std::string status_copy;
        bool status_err = false;
        bool fetched_copy = false;
        std::vector<ReplayEntry> comm_copy;
        {
            std::lock_guard<std::mutex> lk(cr.mtx);
            if (cr.has_pending_play) {
                ready_to_play = std::move(cr.pending_play);
                cr.has_pending_play = false;
                should_play = true;
            }
            status_copy = cr.status_msg;
            status_err = cr.status_is_err;
            fetched_copy = cr.fetched;
            comm_copy = cr.items;
        }
        if (should_play) {
            if (callbacks.on_play_replay) callbacks.on_play_replay(ready_to_play);
            scanned = false;
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }

        auto matches_filter = [](const ReplayEntry& r, const char* q) -> bool {
            if (!q || q[0] == '\0') return true;
            auto lower = [](std::string s) {
                for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return s;
            };
            const std::string lq = lower(q);
            return lower(r.game).find(lq) != std::string::npos ||
                   lower(r.p1_name).find(lq) != std::string::npos ||
                   lower(r.p2_name).find(lq) != std::string::npos;
        };

        const bool is_busy = cr.busy.load();
        if (ImGui::BeginTabBar("##ReplaysTabBar")) {
            // ================= TAB 1: LOCAL =================
            if (ImGui::BeginTabItem(tr(lang, "My Replays (Local)##RepTabLoc", "Meus Replays (Local)##RepTabLoc", "Mis Replays (Local)##RepTabLoc"))) {
                ImGui::Spacing();
                ImGui::TextColored(theme.accent, "%s (%zu)",
                    tr(lang, "SAVED REPLAYS (.SBREP)", "REPLAYS SALVOS (.SBREP)", "REPLAYS GUARDADOS (.SBREP)"),
                    state.replays.size());
                ImGui::SameLine();
                if (ImGui::SmallButton(tr(lang, "Refresh##RepRef", "Atualizar##RepRef", "Actualizar##RepRef"))) {
                    scan_local_replays(state.replays);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(tr(lang, "Open Folder##RepDir", "Abrir Pasta##RepDir", "Abrir Carpeta##RepDir"))) {
                    std::error_code ec;
                    const auto rep_dir = core::speedruns_file_path().parent_path() / "replays";
                    std::filesystem::create_directories(rep_dir, ec);
#ifdef _WIN32
                    ShellExecuteA(nullptr, "open", rep_dir.string().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(200.0f);
                ImGui::InputTextWithHint("##RepFilter", tr(lang, "Filter game or player...", "Filtrar jogo ou jogador...", "Filtrar juego o jugador..."), rep_filter, sizeof(rep_filter));
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::BeginChild("##ReplaysList", ImVec2(0.0f, ImGui::GetContentRegionAvail().y - 46.0f), true);
                if (state.replays.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_Text, theme.muted);
                    ImGui::TextWrapped("%s", tr(lang,
                        "No replays yet. Online, KOTH, Offline & Speedrun matches are recorded automatically into replays/!",
                        "Nenhum replay ainda. Partidas Online, KOTH, Offline e Speedrun são gravadas automaticamente em replays/!",
                        "Aún no hay replays. ¡Las partidas Online, KOTH, Offline y Speedrun se graban automáticamente en replays/!"));
                    ImGui::PopStyleColor();
                } else {
                    std::string delete_path;
                    for (const auto& rep : state.replays) {
                        if (!matches_filter(rep, rep_filter)) continue;
                        ImGui::PushID(rep.id.c_str());
                        const bool is_sr = (rep.p2_name == "Speedrun");
                        const bool is_off = (rep.p2_name == "Offline");
                        const char* badge = is_sr ? "[SPEEDRUN]" : (is_off ? "[OFFLINE]" : "[ONLINE]");
                        const ImVec4 badge_col = is_sr ? theme.accent : (is_off ? theme.muted : theme.green);

                        const uint32_t total_sec = rep.total_frames / 60u;
                        char dur[16];
                        std::snprintf(dur, sizeof(dur), "%02u:%02u", total_sec / 60u, total_sec % 60u);
                        ImGui::TextColored(badge_col, "%s", badge);
                        ImGui::SameLine();
                        ImGui::TextColored(theme.text, "%s",
                            (is_sr || is_off)
                                ? rep.p1_name.c_str()
                                : (rep.p1_name + " vs " + rep.p2_name).c_str());
                        ImGui::SameLine();
                        ImGui::TextColored(theme.sub, " | %s | %s | %s", rep.game.c_str(), dur, rep.timestamp.c_str());

                        const float right_x = ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 235.0f;
                        if (right_x > ImGui::GetCursorPosX() + 8.0f) ImGui::SameLine(right_x);
                        else ImGui::SameLine();

                        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
                        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
                        if (ImGui::SmallButton(tr(lang, "Watch##RepWatch", "Assistir##RepWatch", "Ver##RepWatch"))) {
                            if (callbacks.on_play_replay) callbacks.on_play_replay(rep);
                            scanned = false;
                            state.active_modal = ModalType::None;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::SameLine();
                        if (is_busy || state.profile.server_host.empty()) ImGui::BeginDisabled();
                        if (ImGui::SmallButton(tr(lang, "Publish##RepPub", "Publicar##RepPub", "Publicar##RepPub"))) {
                            start_upload_replay(state.profile.server_host, rep, lang);
                        }
                        if (is_busy || state.profile.server_host.empty()) ImGui::EndDisabled();
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                            ImGui::SetTooltip("%s", tr(lang, "Share this replay with everyone on the platform.", "Compartilhar este replay com todos na plataforma.", "Compartir este replay con todos en la plataforma."));
                        }
                        ImGui::SameLine();
                        ImGui::PushStyleColor(ImGuiCol_Button, theme.card_bg);
                        ImGui::PushStyleColor(ImGuiCol_Text, theme.red);
                        if (ImGui::SmallButton(tr(lang, "Delete##RepDel", "Excluir##RepDel", "Borrar##RepDel"))) {
                            delete_path = rep.file_path;
                        }
                        ImGui::PopStyleColor(2);
                        ImGui::Separator();
                        ImGui::PopID();
                    }
                    if (!delete_path.empty()) {
                        std::error_code ec;
                        std::filesystem::remove(delete_path, ec);
                        scan_local_replays(state.replays);
                    }
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }

            // ================= TAB 2: COMMUNITY =================
            if (ImGui::BeginTabItem(tr(lang, "Community (Online)##RepTabComm", "Comunidade (Online)##RepTabComm", "Comunidad (Online)##RepTabComm"))) {
                if (!fetched_copy && !is_busy && !state.profile.server_host.empty()) {
                    start_fetch_community_replays(state.profile.server_host, lang);
                }
                ImGui::Spacing();
                ImGui::TextColored(theme.accent, "%s (%zu)",
                    tr(lang, "COMMUNITY REPLAYS", "REPLAYS DA COMUNIDADE", "REPLAYS DE LA COMUNIDAD"),
                    comm_copy.size());
                ImGui::SameLine();
                if (is_busy || state.profile.server_host.empty()) ImGui::BeginDisabled();
                if (ImGui::SmallButton(tr(lang, "Refresh##RepCommRef", "Atualizar##RepCommRef", "Actualizar##RepCommRef"))) {
                    start_fetch_community_replays(state.profile.server_host, lang);
                }
                if (is_busy || state.profile.server_host.empty()) ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::SetNextItemWidth(220.0f);
                ImGui::InputTextWithHint("##RepCommFilter", tr(lang, "Filter game or player...", "Filtrar jogo ou jogador...", "Filtrar juego o jugador..."), rep_filter, sizeof(rep_filter));
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::BeginChild("##CommunityReplaysList", ImVec2(0.0f, ImGui::GetContentRegionAvail().y - 46.0f), true);
                if (state.profile.server_host.empty()) {
                    ImGui::TextColored(theme.muted, "%s", tr(lang, "Connect to the lobby server to browse community replays.", "Conecte-se ao servidor para ver os replays da comunidade.", "Conéctate al servidor para ver los replays de la comunidad."));
                } else if (comm_copy.empty()) {
                    ImGui::PushStyleColor(ImGuiCol_Text, theme.muted);
                    ImGui::TextWrapped("%s", is_busy
                        ? tr(lang, "Loading replays...", "Carregando replays...", "Cargando replays...")
                        : tr(lang,
                            "No community replays published yet. Go to 'My Replays (Local)' and click 'Publish' to share one with everyone!",
                            "Nenhum replay publicado ainda. Vá em 'Meus Replays (Local)' e clique em 'Publicar' para compartilhar com todo mundo!",
                            "Aún no hay replays publicados. ¡Ve a 'Mis Replays (Local)' y pulsa 'Publicar' para compartirlo con todos!"));
                    ImGui::PopStyleColor();
                } else {
                    for (const auto& rep : comm_copy) {
                        if (!matches_filter(rep, rep_filter)) continue;
                        ImGui::PushID(("comm_" + rep.id).c_str());
                        const bool is_sr = (rep.p2_name == "Speedrun");
                        const bool is_off = (rep.p2_name == "Offline");
                        const char* badge = is_sr ? "[SPEEDRUN]" : (is_off ? "[OFFLINE]" : "[ONLINE]");
                        const ImVec4 badge_col = is_sr ? theme.accent : (is_off ? theme.muted : theme.green);

                        const uint32_t total_sec = rep.total_frames / 60u;
                        char dur[16];
                        std::snprintf(dur, sizeof(dur), "%02u:%02u", total_sec / 60u, total_sec % 60u);
                        ImGui::TextColored(badge_col, "%s", badge);
                        ImGui::SameLine();
                        ImGui::TextColored(theme.text, "%s",
                            (is_sr || is_off)
                                ? rep.p1_name.c_str()
                                : (rep.p1_name + " vs " + rep.p2_name).c_str());
                        ImGui::SameLine();
                        ImGui::TextColored(theme.sub, " | %s | %s | %s", rep.game.c_str(), dur, rep.timestamp.c_str());

                        const float right_x = ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - 92.0f;
                        if (right_x > ImGui::GetCursorPosX() + 8.0f) ImGui::SameLine(right_x);
                        else ImGui::SameLine();

                        ImGui::PushStyleColor(ImGuiCol_Button, theme.green);
                        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(10, 20, 14, 255));
                        if (is_busy) ImGui::BeginDisabled();
                        if (ImGui::SmallButton(tr(lang, "Watch##CommWatch", "Assistir##CommWatch", "Ver##CommWatch"))) {
                            start_download_and_play_replay(state.profile.server_host, rep, lang);
                        }
                        if (is_busy) ImGui::EndDisabled();
                        ImGui::PopStyleColor(2);
                        ImGui::Separator();
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        ImGui::Spacing();
        if (ImGui::Button(tr(lang, "Close##RepClose", "Fechar##RepClose", "Cerrar##RepClose"), ImVec2(120.0f, 32.0f))) {
            scanned = false;
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        if (!status_copy.empty()) {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6.0f);
            ImGui::TextColored(status_err ? theme.red : theme.accent, "%s", status_copy.c_str());
        }
        ImGui::EndPopup();
    } else {
        scanned = false;
    }
    if (!open) {
        scanned = false;
        state.active_modal = ModalType::None;
    }
}

void render_play_offline_modal(
    LobbyState& state,
    const core::EmulatorRegistry& registry,
    const ThemePalette& theme,
    const ModalCallbacks& callbacks
) {
    center_next_modal(580.0f, 440.0f);
    bool open = true;
    if (ImGui::BeginPopupModal("Play Offline##Modal8", &open, ImGuiWindowFlags_NoResize)) {
        static int emu_idx = 0;
        static int rom_idx = -1;
        static int last_scanned_emu = -1;
        static std::vector<std::string> scanned_roms;
        static char custom_rom[512] = {};
        const int lang = state.profile.language_idx;

        const auto& emus = registry.emulators();
        if (emus.empty()) {
            ImGui::TextColored(theme.red, "%s", tr(lang, "No emulators configured in emulators.json.", "Nenhum emulador configurado em emulators.json.", "No hay emuladores configurados en emulators.json."));
        } else {
            emu_idx = std::clamp(emu_idx, 0, static_cast<int>(emus.size()) - 1);
            if (ImGui::BeginCombo(tr(lang, "Emulator", "Emulador", "Emulador"), emus[emu_idx].name.c_str())) {
                for (int i = 0; i < static_cast<int>(emus.size()); ++i) {
                    const bool sel = (emu_idx == i);
                    if (ImGui::Selectable(emus[i].name.c_str(), sel)) {
                        emu_idx = i;
                        last_scanned_emu = -1;
                        rom_idx = -1;
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            if (last_scanned_emu != emu_idx) {
                scanned_roms = registry.scan_roms(emus[emu_idx]);
                last_scanned_emu = emu_idx;
            }

            ImGui::SameLine();
            if (ImGui::Button(tr(lang, "Refresh ROMs##OffRef", "Atualizar ROMs##OffRef", "Actualizar ROMs##OffRef"))) {
                scanned_roms = registry.scan_roms(emus[emu_idx]);
                rom_idx = -1;
            }

            ImGui::Spacing();
            ImGui::TextColored(theme.sub, "%s: %s",
                tr(lang, "ROMs folder", "Pasta de ROMs", "Carpeta de ROMs"),
                emus[emu_idx].roms_dir.empty() ? tr(lang, "(not set)", "(não definida)", "(no definida)") : emus[emu_idx].roms_dir.c_str());

            ImGui::BeginChild("##OfflineRomList", ImVec2(0.0f, 220.0f), true);
            if (scanned_roms.empty()) {
                ImGui::TextColored(theme.muted, "%s", tr(lang, "No ROMs found. Browse a ROM file below.", "Nenhuma ROM encontrada. Selecione uma ROM abaixo.", "No se encontraron ROMs. Selecciona una ROM abajo."));
            } else {
                for (int i = 0; i < static_cast<int>(scanned_roms.size()); ++i) {
                    const std::string fname = std::filesystem::path(scanned_roms[i]).filename().string();
                    if (ImGui::Selectable(fname.c_str(), rom_idx == i)) {
                        rom_idx = i;
                        std::snprintf(custom_rom, sizeof(custom_rom), "%s", scanned_roms[i].c_str());
                    }
                }
            }
            ImGui::EndChild();

            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 165.0f);
            ImGui::InputTextWithHint("##OfflineRomPath", tr(lang, "Optional ROM path (.sfc / .smc / .zip)...", "Caminho opcional da ROM (.sfc / .smc / .zip)...", "Ruta opcional de la ROM (.sfc / .smc / .zip)..."), custom_rom, sizeof(custom_rom));
            ImGui::SameLine();
            if (ImGui::Button(tr(lang, "Browse ROM...##OffBr", "Procurar ROM...##OffBr", "Buscar ROM...##OffBr"))) {
                std::string chosen;
                if (browse_open_file(chosen, "Select ROM File", "ROM Files (*.sfc;*.smc;*.zip;*.7z)\0*.sfc;*.smc;*.zip;*.7z\0All Files (*.*)\0*.*\0")) {
                    std::snprintf(custom_rom, sizeof(custom_rom), "%s", chosen.c_str());
                }
            }

            if (emus[emu_idx].executable_path.empty()) {
                ImGui::TextColored(theme.red, "%s", tr(lang, "Emulator executable not found. Check emulators.json.", "Executável do emulador não encontrado. Verifique emulators.json.", "No se encontró el ejecutable del emulador. Revisa emulators.json."));
            }

            ImGui::Spacing();
            ImGui::Separator();
            if (ImGui::Button(tr(lang, "Launch Offline##OffGo", "Jogar Offline##OffGo", "Jugar Offline##OffGo"), ImVec2(150.0f, 34.0f))) {
                if (callbacks.on_launch_offline) {
                    callbacks.on_launch_offline(emus[emu_idx].id, custom_rom);
                }
                if (!emus[emu_idx].executable_path.empty()) {
                    state.active_modal = ModalType::None;
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::SameLine();
            if (ImGui::Button(tr(lang, "Close##OffCls", "Fechar##OffCls", "Cerrar##OffCls"), ImVec2(100.0f, 34.0f))) {
                state.active_modal = ModalType::None;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    if (!open) {
        state.active_modal = ModalType::None;
    }
}

constexpr const char* kHostFormats[] = { "Free Play", "FT2", "FT3", "FT5", "FT10", "FT20" };

bool stepper_box(const char* id, int& value, int min_v, int max_v, const ThemePalette& theme) {
    bool changed = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = 126.0f;
    const float h = 38.0f;

    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), to_imu32(theme.card_bg), 8.0f);
    dl->AddRect(p0, ImVec2(p0.x + w, p0.y + h), to_imu32(theme.border), 8.0f);

    ImGui::PushID(id);
    if (ImGui::InvisibleButton("##dec", ImVec2(36.0f, h))) {
        if (value > min_v) { --value; changed = true; }
    }
    const bool dec_hov = ImGui::IsItemHovered();
    if (dec_hov) {
        dl->AddRectFilled(p0, ImVec2(p0.x + 36.0f, p0.y + h), to_imu32(theme.hover_bg), 8.0f);
    }
    const ImVec2 lts = ImGui::CalcTextSize("<");
    dl->AddText(ImVec2(p0.x + (36.0f - lts.x) * 0.5f, p0.y + (h - lts.y) * 0.5f - 1.5f),
        dec_hov ? to_imu32(theme.text) : to_imu32(theme.sub), "<");

    char val_buf[16];
    std::snprintf(val_buf, sizeof(val_buf), "%d", value);
    const ImVec2 vts = ImGui::CalcTextSize(val_buf);
    dl->AddText(ImVec2(p0.x + (w - vts.x) * 0.5f, p0.y + (h - vts.y) * 0.5f - 1.5f),
        to_imu32(theme.text), val_buf);

    ImGui::SameLine(0.0f, w - 72.0f);
    if (ImGui::InvisibleButton("##inc", ImVec2(36.0f, h))) {
        if (value < max_v) { ++value; changed = true; }
    }
    const bool inc_hov = ImGui::IsItemHovered();
    if (inc_hov) {
        dl->AddRectFilled(ImVec2(p0.x + w - 36.0f, p0.y), ImVec2(p0.x + w, p0.y + h), to_imu32(theme.hover_bg), 8.0f);
    }
    const ImVec2 rts = ImGui::CalcTextSize(">");
    dl->AddText(ImVec2(p0.x + w - 36.0f + (36.0f - rts.x) * 0.5f, p0.y + (h - rts.y) * 0.5f - 1.5f),
        inc_hov ? to_imu32(theme.text) : to_imu32(theme.sub), ">");

    ImGui::PopID();
    return changed;
}

void render_host_match_modal(LobbyState& state, const TextureAtlas& atlas, const ThemePalette& theme, const ModalCallbacks& callbacks) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(660.0f, 485.0f), ImGuiCond_Always);
    bool open = true;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::BeginPopupModal("Host Match Configuration##Modal9", &open,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar))
    {
        auto& draft = state.host_draft;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 win_p0 = ImGui::GetWindowPos();
        const float win_w = ImGui::GetWindowWidth();
        const float win_h = ImGui::GetWindowHeight();

        // 1. Custom Header Bar (matching hubmenu.cpp)
        const float hdr_h = 54.0f;
        dl->AddRectFilled(win_p0, ImVec2(win_p0.x + win_w, win_p0.y + hdr_h), to_imu32(theme.bar_bg), 12.0f, ImDrawFlags_RoundCornersTop);
        dl->AddLine(ImVec2(win_p0.x, win_p0.y + hdr_h), ImVec2(win_p0.x + win_w, win_p0.y + hdr_h), to_imu32(theme.border));
        dl->AddRect(win_p0, ImVec2(win_p0.x + win_w, win_p0.y + win_h), to_imu32(theme.border), 12.0f);
        dl->AddRectFilled(ImVec2(win_p0.x + 22.0f, win_p0.y + 16.0f), ImVec2(win_p0.x + 26.0f, win_p0.y + 38.0f), to_imu32(theme.accent));
        const int lang = state.profile.language_idx;
        dl->AddText(ImVec2(win_p0.x + 36.0f, win_p0.y + 15.0f), to_imu32(theme.text),
            tr(lang, "HOST SNES MATCH", "CRIAR SALA SNES", "CREAR SALA SNES"));

        // Close [x] button (centered)
        {
            const ImVec2 cp0(win_p0.x + win_w - 46.0f, win_p0.y + 11.0f);
            const ImVec2 csz(32.0f, 32.0f);
            ImGui::SetCursorScreenPos(cp0);
            if (ImGui::InvisibleButton("x##CloseHostModal", csz)) {
                state.active_modal = ModalType::None;
                ImGui::CloseCurrentPopup();
            }
            const bool chov = ImGui::IsItemHovered();
            dl->AddRectFilled(cp0, ImVec2(cp0.x + csz.x, cp0.y + csz.y),
                chov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg), 6.0f);
            dl->AddRect(cp0, ImVec2(cp0.x + csz.x, cp0.y + csz.y),
                chov ? to_imu32(theme.accent) : to_imu32(theme.border), 6.0f);
            const ImVec2 xts = ImGui::CalcTextSize("x");
            dl->AddText(ImVec2(cp0.x + (csz.x - xts.x) * 0.5f, cp0.y + (csz.y - xts.y) * 0.5f - 3.5f),
                chov ? to_imu32(theme.text) : to_imu32(theme.sub), "x");
        }

        // Body content with 24px horizontal padding
        ImGui::SetCursorScreenPos(ImVec2(win_p0.x + 24.0f, win_p0.y + hdr_h + 16.0f));
        ImGui::BeginGroup();
        const float body_w = win_w - 48.0f;

        // 2. Game Info Card
        {
            const ImVec2 cp0 = ImGui::GetCursorScreenPos();
            const float card_h = 66.0f;
            dl->AddRectFilled(cp0, ImVec2(cp0.x + body_w, cp0.y + card_h), to_imu32(theme.card_bg), 8.0f);
            dl->AddRect(cp0, ImVec2(cp0.x + body_w, cp0.y + card_h), to_imu32(theme.border), 8.0f);

            const std::string stem = std::filesystem::path(draft.game_name).stem().string();
            const ImVec2 th0(cp0.x + 10.0f, cp0.y + 9.0f);
            const ImVec2 th1(th0.x + 64.0f, th0.y + 48.0f); // 4:3 mini thumb
            if (SDL_Texture* tex = atlas.thumbnail(stem)) {
                dl->AddImage(reinterpret_cast<ImTextureID>(tex), th0, th1);
            } else {
                dl->AddRectFilled(th0, th1, IM_COL32(30, 58, 138, 255), 4.0f);
            }
            dl->AddRect(th0, th1, to_imu32(theme.border), 4.0f);

            dl->AddText(ImVec2(th1.x + 14.0f, cp0.y + 10.0f), to_imu32(theme.text), stem.c_str());
            dl->AddText(ImVec2(th1.x + 14.0f, cp0.y + 34.0f), to_imu32(theme.sub),
                tr(lang, "bsnes-netplay  |  Ready to Host", "bsnes-netplay  |  Pronto para Criar Sala", "bsnes-netplay  |  Listo para Crear Sala"));
            ImGui::Dummy(ImVec2(body_w, card_h));
        }

        ImGui::Dummy(ImVec2(0.0f, 12.0f));

        // 3. Connection Mode Cards (DIRECT P2P vs CLOUD RELAY)
        ImGui::TextColored(theme.sub, "%s", tr(lang, "CONNECTION MODE", "MODO DE CONEXÃO", "MODO DE CONEXIÓN"));
        {
            const float mw = (body_w - 14.0f) * 0.5f;
            const float mh = 78.0f;
            const char* titles[2] = {
                tr(lang, "DIRECT P2P", "P2P DIRETO", "P2P DIRECTO"),
                tr(lang, "CLOUD RELAY", "RELAY NA NUVEM", "RELAY EN LA NUBE")
            };
            const char* descs[2]  = {
                tr(lang, "Lowest latency direct UDP", "UDP direto de menor latência", "UDP directo de menor latencia"),
                tr(lang, "Fallback when NAT blocks P2P", "Alternativa quando NAT bloqueia P2P", "Alternativa si NAT bloquea P2P")
            };
            for (int m = 0; m < 2; ++m) {
                if (m > 0) ImGui::SameLine(0.0f, 14.0f);
                const bool is_sel = (draft.mode_idx == m);
                const ImVec2 mp0 = ImGui::GetCursorScreenPos();
                ImGui::PushID(820 + m);
                if (ImGui::InvisibleButton("##mode_card", ImVec2(mw, mh))) {
                    draft.mode_idx = m;
                }
                const bool hov = ImGui::IsItemHovered();
                dl->AddRectFilled(mp0, ImVec2(mp0.x + mw, mp0.y + mh),
                    is_sel ? to_imu32(theme.sel_bg) : (hov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg)), 8.0f);
                dl->AddRect(mp0, ImVec2(mp0.x + mw, mp0.y + mh),
                    is_sel ? to_imu32(theme.accent) : to_imu32(theme.border), 8.0f);
                dl->AddText(ImVec2(mp0.x + 16.0f, mp0.y + 14.0f),
                    is_sel ? to_imu32(theme.accent) : to_imu32(theme.text), titles[m]);
                dl->AddText(ImVec2(mp0.x + 16.0f, mp0.y + 42.0f),
                    is_sel ? to_imu32(theme.text) : to_imu32(theme.sub), descs[m]);
                ImGui::PopID();
            }
        }

        ImGui::Dummy(ImVec2(0.0f, 18.0f));
        dl->AddLine(
            ImVec2(win_p0.x + 24.0f, ImGui::GetCursorScreenPos().y),
            ImVec2(win_p0.x + win_w - 24.0f, ImGui::GetCursorScreenPos().y),
            to_imu32(theme.border)
        );
        ImGui::Dummy(ImVec2(0.0f, 12.0f));

        // 6. Footer Buttons (pixel-centered vertically)
        {
            const ImVec2 sbp0 = ImGui::GetCursorScreenPos();
            const ImVec2 sbsz(180.0f, 40.0f);
            const bool sclick = ImGui::InvisibleButton("Start Hosting##HostBtn", sbsz);
            const bool shov = ImGui::IsItemHovered();
            const bool sact = ImGui::IsItemActive();
            const ImU32 sbg = sact ? IM_COL32(28, 173, 82, 255) : (shov ? IM_COL32(61, 219, 117, 255) : to_imu32(theme.green));
            dl->AddRectFilled(sbp0, ImVec2(sbp0.x + sbsz.x, sbp0.y + sbsz.y), sbg, 8.0f);
            const char* host_btn_lbl = tr(lang, "Start Hosting", "Abrir Sala", "Abrir Sala");
            const ImVec2 sts = ImGui::CalcTextSize(host_btn_lbl);
            dl->AddText(ImVec2(sbp0.x + (sbsz.x - sts.x) * 0.5f, sbp0.y + (sbsz.y - sts.y) * 0.5f - 2.5f),
                IM_COL32(10, 20, 14, 255), host_btn_lbl);
            if (sclick) {
                if (callbacks.on_confirm_host) callbacks.on_confirm_host(draft);
                state.active_modal = ModalType::None;
                ImGui::CloseCurrentPopup();
            }
        }

        ImGui::SameLine(0.0f, 12.0f);
        {
            const ImVec2 cbp0 = ImGui::GetCursorScreenPos();
            const ImVec2 cbsz(130.0f, 40.0f);
            const bool cclick = ImGui::InvisibleButton("Cancel##HostCancelBtn", cbsz);
            const bool chov = ImGui::IsItemHovered();
            const bool cact = ImGui::IsItemActive();
            const ImU32 cbg = cact ? to_imu32(theme.sel_bg) : (chov ? to_imu32(theme.hover_bg) : to_imu32(theme.card_bg));
            dl->AddRectFilled(cbp0, ImVec2(cbp0.x + cbsz.x, cbp0.y + cbsz.y), cbg, 8.0f);
            dl->AddRect(cbp0, ImVec2(cbp0.x + cbsz.x, cbp0.y + cbsz.y),
                chov ? to_imu32(theme.accent) : to_imu32(theme.border), 8.0f);
            const char* cancel_btn_lbl = tr(lang, "Cancel", "Cancelar", "Cancelar");
            const ImVec2 cts = ImGui::CalcTextSize(cancel_btn_lbl);
            dl->AddText(ImVec2(cbp0.x + (cbsz.x - cts.x) * 0.5f, cbp0.y + (cbsz.y - cts.y) * 0.5f - 2.5f),
                to_imu32(theme.text), cancel_btn_lbl);
            if (cclick) {
                state.active_modal = ModalType::None;
                ImGui::CloseCurrentPopup();
            }
        }

        ImGui::EndGroup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    if (!open) {
        state.active_modal = ModalType::None;
    }
}

void render_spectate_modal(LobbyState& state, const ThemePalette& theme, const ModalCallbacks& callbacks) {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(760.0f, 620.0f), ImGuiCond_FirstUseEver);
    bool open = true;
    if (ImGui::BeginPopupModal("Live Spectate##Modal10", &open, 0)) {
        const int lang = state.profile.language_idx;
        ImGui::TextColored(theme.text, "%s vs %s", state.spectate.p1_name.c_str(), state.spectate.p2_name.c_str());
        ImGui::SameLine();
        ImGui::TextColored(theme.sub, "- %s", state.spectate.game.c_str());
        const std::string spec_txt = std::string(tr(lang, "Watching", "Assistindo", "Viendo")) + ": " + std::to_string(state.spectate.spectator_count);
        const float sw = ImGui::CalcTextSize(spec_txt.c_str()).x;
        ImGui::SameLine(std::max(10.0f, ImGui::GetWindowWidth() - sw - 20.0f));
        ImGui::TextColored(theme.accent, "%s", spec_txt.c_str());
        ImGui::Separator();
        ImGui::Spacing();

        const float avail_w = ImGui::GetContentRegionAvail().x;
        const float avail_h = std::max(120.0f, ImGui::GetContentRegionAvail().y - 46.0f);
        if (state.spectate.texture && state.spectate.width > 0 && state.spectate.height > 0) {
            const float aspect = 4.0f / 3.0f;
            float dw = avail_w;
            float dh = dw / aspect;
            if (dh > avail_h) {
                dh = avail_h;
                dw = dh * aspect;
            }
            const float pad_x = std::max(0.0f, (avail_w - dw) * 0.5f);
            const float pad_y = std::max(0.0f, (avail_h - dh) * 0.5f);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad_x);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + pad_y);
            ImGui::Image(reinterpret_cast<ImTextureID>(state.spectate.texture), ImVec2(dw, dh));
        } else {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + avail_h * 0.45f);
            const float tw = ImGui::CalcTextSize(state.spectate.status.c_str()).x;
            ImGui::SetCursorPosX(std::max(10.0f, (ImGui::GetWindowWidth() - tw) * 0.5f));
            ImGui::TextColored(theme.sub, "%s", state.spectate.status.c_str());
        }

        ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 34.0f - 14.0f);
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button(tr(lang, "Close##SpecCls", "Fechar##SpecCls", "Cerrar##SpecCls"), ImVec2(120.0f, 30.0f))) {
            if (callbacks.on_close_spectate) callbacks.on_close_spectate();
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!open) {
        if (callbacks.on_close_spectate) callbacks.on_close_spectate();
        state.active_modal = ModalType::None;
    }
}

void render_quick_guide_modal(LobbyState& state, const ThemePalette& theme) {
    const int lang = state.profile.language_idx;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float ui_scale = std::clamp(vp->WorkSize.y / 720.0f, 0.85f, 1.35f);
    const float modal_w = std::min(vp->WorkSize.x - 32.0f, std::round(660.0f * ui_scale));
    const float modal_h = std::min(vp->WorkSize.y - 32.0f, std::round(530.0f * ui_scale));
    ImGui::SetNextWindowSize(ImVec2(modal_w, modal_h), ImGuiCond_Appearing);
    bool open = true;
    const char* popup_title = tr(lang, "Quick Guide###Modal11", "Guia Rápido###Modal11", "Guía Rápida###Modal11");
    if (ImGui::BeginPopupModal(popup_title, &open, ImGuiWindowFlags_NoResize)) {
        ImGui::TextColored(
            theme.accent,
            "%s",
            tr(lang, "SUPER BBATTLE - QUICK GUIDE", "SUPER BBATTLE - GUIA RÁPIDO", "SUPER BBATTLE - GUÍA RÁPIDA")
        );
        ImGui::TextColored(
            theme.sub,
            "%s",
            tr(
                lang,
                "Everything you need to start playing online, talk in voice chat, and use shortcuts.",
                "Tudo o que você precisa para jogar online, usar o chat de voz e os atalhos.",
                "Todo lo que necesitas para jugar online, usar el chat de voz y los atajos."
            )
        );
        ImGui::Separator();
        ImGui::Spacing();

        const float footer_h = std::round(44.0f * ui_scale);
        ImGui::BeginChild("##QuickGuideScroll", ImVec2(0.0f, -footer_h), false);

        // Current PTT key label
        const int vk = state.profile.voice_ptt_vk;
        char ptt_buf[24] = "V";
        if (vk >= 'A' && vk <= 'Z') {
            ptt_buf[0] = static_cast<char>(vk);
            ptt_buf[1] = '\0';
        } else if (vk >= '0' && vk <= '9') {
            ptt_buf[0] = static_cast<char>(vk);
            ptt_buf[1] = '\0';
        } else if (vk >= 0x70 && vk <= 0x7B) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "F%d", vk - 0x6F);
        } else if (vk == 0x12 || vk == 0xA4 || vk == 0xA5) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "Alt");
        } else if (vk == 0x10 || vk == 0xA0 || vk == 0xA1) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "Shift");
        } else if (vk == 0x11 || vk == 0xA2 || vk == 0xA3) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "Ctrl");
        } else if (vk == 0x20) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "Space");
        } else if (vk == 0x05) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "Mouse4");
        } else if (vk == 0x06) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "Mouse5");
        } else if (vk > 0) {
            std::snprintf(ptt_buf, sizeof(ptt_buf), "VK 0x%02X", vk);
        }

        auto bullet_wrapped = [](const char* text) {
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::TextWrapped("%s", text);
        };

        // Section 1: Online & Rooms
        ImGui::TextColored(theme.accent, "%s", tr(lang, "1. PLAYING ONLINE & ROOMS", "1. JOGANDO ONLINE E SALAS", "1. JUGAR ONLINE Y SALAS"));
        bullet_wrapped(tr(lang, "Use Games and Translated tabs to browse ROMs and join rooms (Translated syncs separately).", "Use as abas Jogos e Traduzidas para ver ROMs e salas (Traduzidas sincroniza separado).", "Usa las pestañas Juegos y Traducidas para ver ROMs y salas (Traducidas se sincroniza aparte)."));
        bullet_wrapped(tr(lang, "Click a player to challenge them, or host an open room (P2P or Relay) with custom Frame Delay.", "Clique em um jogador para desafiar ou hospede uma sala aberta (P2P ou Relay) com Delay de Frames.", "Haz clic en un jugador para retarlo o crea una sala abierta (P2P o Relay) con Delay de Frames."));
        bullet_wrapped(tr(lang, "After 1v1 matches, report the result in the banner to update Rankings (confirmed matches count).", "Após partidas 1v1, informe o resultado no banner para atualizar os Rankings (contam partidas confirmadas).", "Tras partidas 1v1, reporta el resultado en el banner para actualizar los Rankings (cuentan partidas confirmadas)."));
        bullet_wrapped(tr(lang, "Use Global Chat (top right) to talk with everyone online, or Spectate to watch live matches.", "Use o Chat Geral (topo direito) para falar com todos online, ou Assistir para ver partidas ao vivo.", "Usa el Chat General (arriba a la derecha) para hablar con todos, o Ver para mirar partidas en vivo."));
        ImGui::Spacing();

        // Section 2: KOTH & Crew Battle
        ImGui::TextColored(theme.accent, "%s", tr(lang, "2. KOTH & CREW BATTLE", "2. KOTH E CREW BATTLE", "2. KOTH Y CREW BATTLE"));
        bullet_wrapped(tr(lang, "Select your ROM in Games/Translated first, then open the KOTH / Crew tab and pick the Format.", "Selecione a ROM em Jogos/Traduzidas primeiro, depois abra a aba KOTH / Crew e escolha o Formato.", "Selecciona tu ROM en Juegos/Traducidas primero, luego abre KOTH / Crew y elige el Formato."));
        bullet_wrapped(tr(lang, "KOTH (Winner Stays): winner stays King (#1) while the loser goes to the back of the queue.", "KOTH (Rei da Mesa): quem vence fica como Rei (#1) e quem perde vai para o fim da fila.", "KOTH (Rey de la Mesa): quien gana sigue como Rey (#1) y quien pierde va al final de la cola."));
        bullet_wrapped(tr(lang, "Crew Battle (Team A vs B): switch between Team A / Team B before starting. Winners stay, losers are KO'd.", "Crew Battle (Time A vs B): escolha Time A / Time B antes de iniciar. Quem vence fica, quem perde sai (KO).", "Crew Battle (Equipo A vs B): elige Equipo A / Equipo B antes de empezar. Quien gana se queda, quien pierde queda KO."));
        bullet_wrapped(tr(lang, "Stay in the room to watch or wait your turn; players report the winner and the host can force result or reset.", "Fique na sala para assistir ou aguardar sua vez; jogadores reportam o vencedor e o host pode forçar ou resetar.", "Quédate en la sala para mirar o esperar turno; los jugadores reportan ganador y el host puede forzar o reiniciar."));
        bullet_wrapped(tr(lang, "Active Crew rooms display the [CREW] tag and live A x B score in the room browser.", "Salas Crew ativas mostram a tag [CREW] e o placar A x B ao vivo na lista de salas.", "Las salas Crew activas muestran [CREW] y el marcador A x B en vivo en la lista de salas."));
        ImGui::Spacing();

        // Section 3: Voice Chat (PTT only)
        ImGui::TextColored(theme.accent, "%s", tr(lang, "3. VOICE CHAT (PUSH-TO-TALK)", "3. CHAT DE VOZ (PUSH-TO-TALK)", "3. CHAT DE VOZ (PUSH-TO-TALK)"));
        bullet_wrapped(tr(lang, "You join voice chat automatically in Games/Translated rooms and matches.", "Você entra no chat de voz automaticamente nas salas de Jogos/Traduzidas e partidas.", "Entras al chat de voz automáticamente en salas de Juegos/Traducidas y partidas."));
        {
            char ptt_line[160];
            std::snprintf(
                ptt_line,
                sizeof(ptt_line),
                tr(
                    lang,
                    "Hold [%s] to talk (PTT only - no open mic).",
                    "Segure [%s] para falar (somente PTT - sem mic aberto).",
                    "Mantén [%s] para hablar (solo PTT - sin mic abierto)."
                ),
                ptt_buf
            );
            bullet_wrapped(ptt_line);
        }
        bullet_wrapped(tr(lang, "Change your microphone, output device, or PTT key in Settings.", "Troque microfone, saída de áudio ou tecla PTT em Configurações.", "Cambia tu micrófono, salida de audio o tecla PTT en Ajustes."));
        ImGui::Spacing();

        // Section 4: Shortcuts
        ImGui::TextColored(theme.accent, "%s", tr(lang, "4. KEYBOARD SHORTCUTS", "4. ATALHOS DE TECLADO", "4. ATAJOS DE TECLADO"));
        bullet_wrapped(tr(lang, "T - Open in-game / spectator chat during a match.", "T - Abrir o chat durante a partida ou modo espectador.", "T - Abrir el chat durante la partida o modo espectador."));
        bullet_wrapped(tr(lang, "Alt + Enter - Toggle fullscreen.", "Alt + Enter - Alternar tela cheia.", "Alt + Enter - Alternar pantalla completa."));
        bullet_wrapped(tr(lang, "Tab / Backspace - Toggle spectator / player overlay HUD.", "Tab / Backspace - Mostrar/ocultar HUD de espectadores/jogadores.", "Tab / Backspace - Mostrar/ocultar HUD de espectadores/jugadores."));
        bullet_wrapped(tr(lang, "F1 - Synchronized game reset during online matches.", "F1 - Reset sincronizado durante partidas online.", "F1 - Reinicio sincronizado durante partidas online."));
        bullet_wrapped(tr(lang, "F2 - Toggle detailed Ping / Rollback / Jitter HUD.", "F2 - Mostrar/ocultar HUD detalhado de Ping / Rollback / Jitter.", "F2 - Mostrar/ocultar HUD detallado de Ping / Rollback / Jitter."));
        bullet_wrapped(tr(lang, "Shift + Tab - Adjust online Run-Ahead frames in-game.", "Shift + Tab - Ajustar quadros de Run-Ahead online em jogo.", "Shift + Tab - Ajustar cuadros de Run-Ahead online en juego."));
        bullet_wrapped(tr(lang, "F8 / F10 / F11 - Speedrun Reset / Pause / Save.", "F8 / F10 / F11 - Speedrun Resetar / Pausar / Salvar.", "F8 / F10 / F11 - Speedrun Reiniciar / Pausar / Guardar."));
        {
            char ptt_shortcut[160];
            std::snprintf(
                ptt_shortcut,
                sizeof(ptt_shortcut),
                tr(lang, "%s - Hold to talk on voice chat (PTT).", "%s - Segurar para falar no chat de voz (PTT).", "%s - Mantener para hablar en el chat de voz (PTT)."),
                ptt_buf
            );
            bullet_wrapped(ptt_shortcut);
        }
        ImGui::Spacing();

        // Section 5: Other Modes, Social & Controls
        ImGui::TextColored(theme.accent, "%s", tr(lang, "5. OTHER MODES, SOCIAL & CONTROLS", "5. OUTROS MODOS, SOCIAL E CONTROLES", "5. OTROS MODOS, SOCIAL Y CONTROLES"));
        bullet_wrapped(tr(lang, "Controls (top bar) - Configure your gamepad or keyboard buttons.", "Controles (topo) - Configure os botões do controle ou teclado.", "Controles (arriba) - Configura los botones del mando o teclado."));
        bullet_wrapped(tr(lang, "Friends & DM - Add players to see who is online, send DMs, and invite in 1 click (supports Crew).", "Amigos e DM - Adicione jogadores para ver quem está online, mandar DM e convidar em 1 clique (inclui Crew).", "Amigos y DM - Añade jugadores para ver quién está online, enviar DMs e invitar en 1 clic (incluye Crew)."));
        bullet_wrapped(tr(lang, "Tournaments - Single-elimination brackets for 4, 8, or 16 players.", "Torneios - Chaves de eliminação simples para 4, 8 ou 16 jogadores.", "Torneos - Llaves de eliminación simple para 4, 8 o 16 jugadores."));
        bullet_wrapped(tr(lang, "Speedrun - Time your runs and compare scores with the community.", "Speedrun - Cronometre suas runs e compare tempos com a comunidade.", "Speedrun - Cronometra tus runs y compara tiempos con la comunidad."));
        bullet_wrapped(tr(lang, "Rankings - Track Winrate, streaks, and top players per game (1v1 & KOTH).", "Rankings - Acompanhe Winrate, sequências e líderes por jogo (1v1 e KOTH).", "Rankings - Sigue Winrate, rachas y mejores jugadores por juego (1v1 y KOTH)."));
        bullet_wrapped(tr(lang, "Replays (.sbrep) - Watch saved Online, KOTH, Crew, Offline, and Speedrun matches.", "Replays (.sbrep) - Assista partidas salvas (Online, KOTH, Crew, Offline e Speedrun).", "Replays (.sbrep) - Mira partidas guardadas (Online, KOTH, Crew, Offline y Speedrun)."));

        ImGui::EndChild();

        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button(tr(lang, "Got it##GuideCls", "Entendi##GuideCls", "Entendido##GuideCls"), ImVec2(std::round(130.0f * ui_scale), std::round(30.0f * ui_scale)))) {
            state.active_modal = ModalType::None;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!open) {
        state.active_modal = ModalType::None;
    }
}

} // namespace

void render_active_modal(
    LobbyState& state,
    core::EmulatorRegistry& registry,
    const TextureAtlas& atlas,
    const ThemePalette& theme,
    const ModalCallbacks& callbacks,
    netcode::AutoUpdater* updater
) {
    switch (state.active_modal) {
        case ModalType::None:
            return;
        case ModalType::Settings:
            ImGui::OpenPopup(tr(state.profile.language_idx, "Settings###Modal1", "Configurações###Modal1", "Ajustes###Modal1"));
            render_settings_modal(state, registry, theme, callbacks, updater);
            break;
        case ModalType::ChallengePlayer:
            ImGui::OpenPopup("Challenge Player##Modal2");
            render_challenge_modal(state, registry, theme, callbacks);
            break;
        case ModalType::IncomingChallenge:
            ImGui::OpenPopup("Incoming Challenge!##Modal3");
            render_incoming_challenge_modal(state, registry, theme, callbacks);
            break;
        case ModalType::ControllerConfig:
            ImGui::OpenPopup("Controller / Input Config##Modal4");
            render_controller_modal(state, registry, theme);
            break;
        case ModalType::PlayerProfile:
            ImGui::OpenPopup(tr(state.profile.language_idx, "Player Profile###Modal5", "Perfil do Jogador###Modal5", "Perfil del Jugador###Modal5"));
            render_profile_modal(state, atlas, theme, callbacks);
            break;
        case ModalType::AutoUpdater:
            ImGui::OpenPopup("Auto-Updater##Modal6");
            render_updater_modal(state, theme, updater, callbacks);
            break;
        case ModalType::ReplaysBrowser:
            ImGui::OpenPopup(tr(state.profile.language_idx, "Replays Browser###Modal7", "Replays###Modal7", "Replays###Modal7"));
            render_replays_modal(state, theme, callbacks);
            break;
        case ModalType::PlayOffline:
            ImGui::OpenPopup("Play Offline##Modal8");
            render_play_offline_modal(state, registry, theme, callbacks);
            break;
        case ModalType::HostMatch:
            ImGui::OpenPopup("Host Match Configuration##Modal9");
            render_host_match_modal(state, atlas, theme, callbacks);
            break;
        case ModalType::LiveSpectate: {
            ImGui::OpenPopup("Live Spectate##Modal10");
            render_spectate_modal(state, theme, callbacks);
            break;
        }
        case ModalType::QuickGuide:
            ImGui::OpenPopup(tr(state.profile.language_idx, "Quick Guide###Modal11", "Guia Rápido###Modal11", "Guía Rápida###Modal11"));
            render_quick_guide_modal(state, theme);
            break;
    }
}

} // namespace client::ui
