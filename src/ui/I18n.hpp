#pragma once

#include <string>

namespace client::ui {

/// Language indices matching UserProfile::language_idx:
/// 0 = English, 1 = Español, 2 = Português
inline const char* tr(int lang, const char* en, const char* pt, const char* es) {
    switch (lang) {
        case 1: return es;
        case 2: return pt;
        default: return en;
    }
}

inline const char* lang_short_code(int lang) {
    switch (lang) {
        case 1: return "ES";
        case 2: return "PT";
        default: return "EN";
    }
}

inline std::string translate_rom_reason(int lang, const std::string& reason) {
    if (reason == "No ROM selected.") {
        return tr(lang, "No ROM selected.", "Nenhuma ROM selecionada.", "Ninguna ROM seleccionada.");
    }
    if (reason == "ROM not found in your ROMs folder.") {
        return tr(lang, "ROM not found in your ROMs folder.", "ROM não encontrada na pasta de ROMs.", "ROM no encontrada en tu carpeta de ROMs.");
    }
    if (reason == "ROM file is empty or unreadable.") {
        return tr(lang, "ROM file is empty or unreadable.", "Arquivo da ROM vazio ou ilegível.", "Archivo de ROM vacío o ilegible.");
    }
    if (reason == "Cannot read ROM file.") {
        return tr(lang, "Cannot read ROM file.", "Não foi possível ler o arquivo da ROM.", "No se puede leer el archivo de ROM.");
    }
    if (reason == "Incompatible ROM (different checksum/version).") {
        return tr(lang,
            "Incompatible ROM (different checksum/version).",
            "ROM incompatível (checksum/versão diferente).",
            "ROM incompatible (checksum/versión diferente).");
    }
    return reason;
}

} // namespace client::ui
