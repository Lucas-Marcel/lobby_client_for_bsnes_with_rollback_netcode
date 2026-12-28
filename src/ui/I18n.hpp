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
    if (reason == "Cannot open ROM file." || reason == "Cannot read ROM file.") {
        return tr(lang, "Cannot open ROM file.", "Não foi possível abrir o arquivo da ROM.", "No se puede abrir el archivo de ROM.");
    }
    if (reason == "Incompatible or corrupt ZIP archive.") {
        return tr(lang, "Incompatible or corrupt ZIP archive.", "Arquivo ZIP incompatível ou corrompido.", "Archivo ZIP incompatible o corrupto.");
    }
    if (reason == "Incompatible or corrupt 7z archive.") {
        return tr(lang, "Incompatible or corrupt 7z archive.", "Arquivo 7z incompatível ou corrompido.", "Archivo 7z incompatible o corrupto.");
    }
    if (reason == "Incompatible SNES ROM size (corrupt or truncated).") {
        return tr(lang,
            "Incompatible SNES ROM size (corrupt or truncated).",
            "Tamanho de ROM SNES incompatível (corrompida ou truncada).",
            "Tamaño de ROM SNES incompatible (corrupta o truncada).");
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
