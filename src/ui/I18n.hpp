#pragma once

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

} // namespace client::ui
