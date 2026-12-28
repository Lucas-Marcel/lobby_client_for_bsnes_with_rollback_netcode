#include "ui/TextureAtlas.hpp"

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#endif

#include "ui/avatar_bitmaps.h"
#include "ui/flag_bitmaps.h"
#if defined(__has_include)
#if __has_include("ui/logo_bitmaps_local.h")
#include "ui/logo_bitmaps_local.h"
#else
#include "ui/logo_bitmaps.h"
#endif
#else
#include "ui/logo_bitmaps.h"
#endif
#include "ui/sidebar_bitmaps.h"

namespace client::ui {

namespace {

/// High-quality premultiplied-alpha area-averaging downsampler so 256x256 icons
/// render at 68x68 without bilinear aliasing/jaggies or dark edge fringes.
std::vector<uint32_t> downsample_argb_area(const uint32_t* src, int src_w, int src_h, int dst_w, int dst_h) {
    std::vector<uint32_t> dst(static_cast<size_t>(dst_w) * dst_h, 0);
    const float scale_x = static_cast<float>(src_w) / static_cast<float>(dst_w);
    const float scale_y = static_cast<float>(src_h) / static_cast<float>(dst_h);

    for (int dy = 0; dy < dst_h; ++dy) {
        const float sy0 = dy * scale_y;
        const float sy1 = (dy + 1) * scale_y;
        const int iy0 = std::max(0, static_cast<int>(std::floor(sy0)));
        const int iy1 = std::min(src_h - 1, static_cast<int>(std::floor(sy1)));

        for (int dx = 0; dx < dst_w; ++dx) {
            const float sx0 = dx * scale_x;
            const float sx1 = (dx + 1) * scale_x;
            const int ix0 = std::max(0, static_cast<int>(std::floor(sx0)));
            const int ix1 = std::min(src_w - 1, static_cast<int>(std::floor(sx1)));

            float acc_a = 0.0f;
            float acc_r = 0.0f;
            float acc_g = 0.0f;
            float acc_b = 0.0f;
            float total_w = 0.0f;

            for (int sy = iy0; sy <= iy1; ++sy) {
                const float wy = std::min(sy1, static_cast<float>(sy + 1)) - std::max(sy0, static_cast<float>(sy));
                if (wy <= 0.0f) continue;

                for (int sx = ix0; sx <= ix1; ++sx) {
                    const float wx = std::min(sx1, static_cast<float>(sx + 1)) - std::max(sx0, static_cast<float>(sx));
                    if (wx <= 0.0f) continue;

                    const float w = wx * wy;
                    const uint32_t px = src[sy * src_w + sx];
                    const float a = static_cast<float>((px >> 24) & 0xFF) / 255.0f;
                    const float r = static_cast<float>((px >> 16) & 0xFF);
                    const float g = static_cast<float>((px >> 8) & 0xFF);
                    const float b = static_cast<float>(px & 0xFF);

                    acc_a += a * w;
                    acc_r += r * a * w;
                    acc_g += g * a * w;
                    acc_b += b * a * w;
                    total_w += w;
                }
            }

            if (total_w > 0.0f && acc_a > 1e-5f) {
                const float avg_a = acc_a / total_w;
                const uint32_t out_a = static_cast<uint32_t>(std::clamp(std::lround(avg_a * 255.0f), 0L, 255L));
                const uint32_t out_r = static_cast<uint32_t>(std::clamp(std::lround(acc_r / acc_a), 0L, 255L));
                const uint32_t out_g = static_cast<uint32_t>(std::clamp(std::lround(acc_g / acc_a), 0L, 255L));
                const uint32_t out_b = static_cast<uint32_t>(std::clamp(std::lround(acc_b / acc_a), 0L, 255L));
                dst[dy * dst_w + dx] = (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
            }
        }
    }

    return dst;
}

/// Generates a crisp 68x68 filmstrip Replays icon (4x supersampled for smooth anti-aliasing)
/// matching the matte light-gray style of the other top-bar icons.
std::vector<uint32_t> generate_filmstrip_icon(int size) {
    const int ss = 4;
    const int w = size * ss;
    const int h = size * ss;
    std::vector<uint32_t> hi(static_cast<size_t>(w) * h, 0);

    auto inside_rounded_rect = [](float x, float y, float x0, float y0, float x1, float y1, float r) -> bool {
        if (x < x0 || x > x1 || y < y0 || y > y1) return false;
        const float cx = std::clamp(x, x0 + r, x1 - r);
        const float cy = std::clamp(y, y0 + r, y1 - r);
        const float dx = x - cx;
        const float dy = y - cy;
        return (dx * dx + dy * dy) <= (r * r);
    };

    const float fx0 = w * 0.12f, fy0 = h * 0.20f;
    const float fx1 = w * 0.88f, fy1 = h * 0.80f;
    const float fr  = w * 0.07f;

    // Two inner film frames
    const float in_y0 = h * 0.34f, in_y1 = h * 0.66f;
    const float f1x0 = w * 0.20f, f1x1 = w * 0.47f;
    const float f2x0 = w * 0.53f, f2x1 = w * 0.80f;
    const float ir = w * 0.025f;

    for (int y = 0; y < h; ++y) {
        const float py = y + 0.5f;
        for (int x = 0; x < w; ++x) {
            const float px = x + 0.5f;
            if (!inside_rounded_rect(px, py, fx0, fy0, fx1, fy1, fr)) {
                continue;
            }

            // Cut out top & bottom sprocket holes (5 holes per row)
            bool cutout = false;
            for (int i = 0; i < 5; ++i) {
                const float hx0 = w * (0.18f + i * 0.145f);
                const float hx1 = hx0 + w * 0.07f;
                if (inside_rounded_rect(px, py, hx0, h * 0.24f, hx1, h * 0.30f, w * 0.015f) ||
                    inside_rounded_rect(px, py, hx0, h * 0.70f, hx1, h * 0.76f, w * 0.015f)) {
                    cutout = true;
                    break;
                }
            }

            // Cut out the two inner film frames
            if (!cutout && (
                inside_rounded_rect(px, py, f1x0, in_y0, f1x1, in_y1, ir) ||
                inside_rounded_rect(px, py, f2x0, in_y0, f2x1, in_y1, ir))) {
                cutout = true;
            }

            if (!cutout) {
                hi[y * w + x] = 0xFF919191u; // Exact match with sidebar_bitmaps.h icons
            }
        }
    }

    return downsample_argb_area(hi.data(), w, h, size, size);
}

/// Generates a crisp 68x68 user-bust Profile icon (Option B, 4x supersampled)
/// in 0xFF919191 matching the matte light-gray style of the other top-bar icons.
std::vector<uint32_t> generate_profile_icon(int size) {
    const int ss = 4;
    const int w = size * ss;
    const int h = size * ss;
    std::vector<uint32_t> hi(static_cast<size_t>(w) * h, 0);

    const float cx = w * 0.50f;
    const float head_cy = h * 0.31f;
    const float head_r  = w * 0.165f;

    const float sh_rx = w * 0.31f;
    const float sh_ry = h * 0.27f;
    const float sh_by = h * 0.80f;
    const float bot_y = h * 0.85f;
    const float cr    = w * 0.04f;

    for (int y = 0; y < h; ++y) {
        const float py = y + 0.5f;
        for (int x = 0; x < w; ++x) {
            const float px = x + 0.5f;
            const float dx = px - cx;

            // Head circle
            const float hdy = py - head_cy;
            const bool in_head = (dx * dx + hdy * hdy) <= (head_r * head_r);

            // Shoulders dome + flat rounded base
            bool in_shoulders = false;
            if (py <= sh_by) {
                const float nx = dx / sh_rx;
                const float ny = (sh_by - py) / sh_ry;
                in_shoulders = (ny >= 0.0f) && (nx * nx + ny * ny <= 1.0f);
            } else if (py <= bot_y) {
                const float x0 = cx - sh_rx;
                const float x1 = cx + sh_rx;
                if (px >= x0 && px <= x1) {
                    if (py <= bot_y - cr) {
                        in_shoulders = true;
                    } else {
                        const float ccx = std::clamp(px, x0 + cr, x1 - cr);
                        const float ccy = bot_y - cr;
                        const float cdx = px - ccx;
                        const float cdy = py - ccy;
                        in_shoulders = (cdx * cdx + cdy * cdy) <= (cr * cr);
                    }
                }
            }

            if (in_head || in_shoulders) {
                hi[y * w + x] = 0xFF919191u;
            }
        }
    }

    return downsample_argb_area(hi.data(), w, h, size, size);
}

/// Generates a crisp 68x68 ROMs folder icon (4x supersampled)
/// in 0xFF919191 matching the matte light-gray style of the other top-bar icons.
std::vector<uint32_t> generate_folder_icon(int size) {
    const int ss = 4;
    const int w = size * ss;
    const int h = size * ss;
    std::vector<uint32_t> hi(static_cast<size_t>(w) * h, 0);

    auto inside_rounded_rect = [](float px, float py, float x0, float y0, float x1, float y1, float r) -> bool {
        if (px < x0 || px > x1 || py < y0 || py > y1) return false;
        const float cx = std::clamp(px, x0 + r, x1 - r);
        const float cy = std::clamp(py, y0 + r, y1 - r);
        const float dx = px - cx;
        const float dy = py - cy;
        return (dx * dx + dy * dy) <= (r * r);
    };

    const float fx0 = w * 0.13f;
    const float fx1 = w * 0.87f;
    const float tab_y0 = h * 0.21f;
    const float tab_x1 = w * 0.45f;
    const float body_y0 = h * 0.29f;
    const float body_y1 = h * 0.79f;
    const float r = w * 0.055f;
    const float tr = w * 0.045f;

    const float gap_y0 = h * 0.365f;
    const float gap_y1 = h * 0.395f;
    const float gap_x0 = w * 0.165f;
    const float gap_x1 = w * 0.835f;

    for (int y = 0; y < h; ++y) {
        const float py = y + 0.5f;
        for (int x = 0; x < w; ++x) {
            const float px = x + 0.5f;
            const bool in_tab = inside_rounded_rect(px, py, fx0, tab_y0, tab_x1, body_y0 + tr, tr);
            const bool in_body = inside_rounded_rect(px, py, fx0, body_y0, fx1, body_y1, r);
            const bool in_gap = (px >= gap_x0 && px <= gap_x1 && py >= gap_y0 && py <= gap_y1);
            if ((in_tab || in_body) && !in_gap) {
                hi[y * w + x] = 0xFF919191u;
            }
        }
    }

    return downsample_argb_area(hi.data(), w, h, size, size);
}

/// Generates a crisp 4x-supersampled triangle arrow icon in 0xFFFFFFFF (tintable via ImDrawList::AddImage).
std::vector<uint32_t> generate_triangle_arrow_icon(int size, bool point_left) {
    const int ss = 4;
    const int w = size * ss;
    const int h = size * ss;
    std::vector<uint32_t> hi(static_cast<size_t>(w) * h, 0);

    const float x_left  = w * 0.24f;
    const float x_right = w * 0.76f;
    const float cy      = h * 0.50f;
    const float half_h  = h * 0.34f;
    const float span_x  = x_right - x_left;

    for (int y = 0; y < h; ++y) {
        const float py = y + 0.5f;
        const float ady = std::fabs(py - cy);
        if (ady > half_h) continue;
        const float t = ady / half_h; // 0 at apex/center, 1 at top/bottom corners
        for (int x = 0; x < w; ++x) {
            const float px = x + 0.5f;
            if (point_left) {
                const float min_x = x_left + t * span_x;
                if (px >= min_x && px <= x_right) {
                    hi[y * w + x] = 0xFFFFFFFFu;
                }
            } else {
                const float max_x = x_right - t * span_x;
                if (px >= x_left && px <= max_x) {
                    hi[y * w + x] = 0xFFFFFFFFu;
                }
            }
        }
    }

    return downsample_argb_area(hi.data(), w, h, size, size);
}

/// Generates a crisp 4x-supersampled open-eye icon in 0xFF919191 matching the other icons.
std::vector<uint32_t> generate_eye_icon(int size) {
    const int ss = 4;
    const int w = size * ss;
    const int h = size * ss;
    std::vector<uint32_t> hi(static_cast<size_t>(w) * h, 0);

    const float cx = w * 0.5f;
    const float cy = h * 0.5f;
    const float half_w = w * 0.42f;
    const float max_h  = h * 0.27f;
    const float ring_outer = w * 0.17f;
    const float ring_inner = w * 0.11f;
    const float pupil_r    = w * 0.065f;

    for (int y = 0; y < h; ++y) {
        const float dy = (y + 0.5f) - cy;
        for (int x = 0; x < w; ++x) {
            const float dx = (x + 0.5f) - cx;
            const float nx = std::fabs(dx) / half_w;
            if (nx >= 1.0f) continue;

            // Smooth almond eye contour: y_bound = max_h * (1 - nx^2)
            const float y_bound = max_h * (1.0f - nx * nx);
            const float ady = std::fabs(dy);
            if (ady > y_bound) continue;

            const float dist = std::sqrt(dx * dx + dy * dy);
            // Outer eye rim, inner iris ring, or center pupil
            const bool on_rim   = (ady >= y_bound * 0.62f);
            const bool on_iris  = (dist <= ring_outer && dist >= ring_inner);
            const bool on_pupil = (dist <= pupil_r);

            if (on_rim || on_iris || on_pupil) {
                hi[y * w + x] = 0xFFCBD5E1u;
            }
        }
    }

    return downsample_argb_area(hi.data(), w, h, size, size);
}

} // namespace

TextureAtlas::~TextureAtlas() {
    shutdown();
}

bool TextureAtlas::init(SDL_Renderer* renderer) {
    shutdown();
    if (!renderer) {
        return false;
    }
    m_renderer = renderer;

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");

    constexpr int kNavIconSize = 68;
    auto make_nav_icon = [&](const uint32_t* src, int w, int h) -> SDL_Texture* {
        const auto filtered = downsample_argb_area(src, w, h, kNavIconSize, kNavIconSize);
        return create_argb_texture(renderer, filtered.data(), kNavIconSize, kNavIconSize);
    };

    icon_settings        = make_nav_icon(s_icon_settings_data, s_sidebar_btn_w, s_sidebar_btn_h);
    icon_controller      = make_nav_icon(s_icon_controller_data, s_sidebar_btn_w, s_sidebar_btn_h);
    icon_play_offline    = make_nav_icon(s_icon_playoffline_data, s_sidebar_btn_w, s_sidebar_btn_h);
    {
        const auto filmstrip = generate_filmstrip_icon(kNavIconSize);
        icon_replays = create_argb_texture(renderer, filmstrip.data(), kNavIconSize, kNavIconSize);
    }
    {
        const auto profile = generate_profile_icon(kNavIconSize);
        icon_player_settings = create_argb_texture(renderer, profile.data(), kNavIconSize, kNavIconSize);
    }
    {
        const auto folder = generate_folder_icon(kNavIconSize);
        icon_roms_folder = create_argb_texture(renderer, folder.data(), kNavIconSize, kNavIconSize);
    }
    {
        const auto eye = generate_eye_icon(32);
        icon_spectators = create_argb_texture(renderer, eye.data(), 32, 32);
    }
    {
        const auto arr_l = generate_triangle_arrow_icon(24, true);
        icon_arrow_left = create_argb_texture(renderer, arr_l.data(), 24, 24);
        const auto arr_r = generate_triangle_arrow_icon(24, false);
        icon_arrow_right = create_argb_texture(renderer, arr_r.data(), 24, 24);
    }
    {
        snes_banner = load_png(renderer, "assets/icons/snes_banner.png");
        if (!snes_banner) {
            snes_banner = load_png(renderer, "../assets/icons/snes_banner.png");
        }
        brand_wordmark = load_png(renderer, "assets/icons/super_bbattle_logo.png");
        if (!brand_wordmark) {
            brand_wordmark = load_png(renderer, "../assets/icons/super_bbattle_logo.png");
        }
    }

    {
        const auto av_small = downsample_argb_area(s_status_avail_data, s_status_avail_w, s_status_avail_h, 20, 20);
        status_available = create_argb_texture(renderer, av_small.data(), 20, 20);
        const auto un_small = downsample_argb_area(s_status_unavail_data, s_status_unavail_w, s_status_unavail_h, 20, 20);
        status_unavailable = create_argb_texture(renderer, un_small.data(), 20, 20);
    }

    if (s_logo_bsnes_w > 0 && s_logo_bsnes_h > 0) {
        logo_bsnes = create_argb_texture(renderer, s_logo_bsnes_data, s_logo_bsnes_w, s_logo_bsnes_h);
        logo_bsnes_w = s_logo_bsnes_w;
        logo_bsnes_h = s_logo_bsnes_h;
    }
    if (s_logo_banner_w > 0 && s_logo_banner_h > 0) {
        logo_banner = create_argb_texture(renderer, s_logo_banner_data, s_logo_banner_w, s_logo_banner_h);
        logo_banner_w = s_logo_banner_w;
        logo_banner_h = s_logo_banner_h;
    }

    constexpr std::array<const char*, 15> kCountries = {
        "AR", "BR", "CA", "CL", "DE", "ES", "FR", "GB", "IT", "JP", "KR", "MX", "PE", "US", "UY"
    };
    for (const char* code : kCountries) {
        if (const uint32_t* data = get_embedded_flag_data(code)) {
            m_flags[code] = create_argb_texture(renderer, data, s_flag_w, s_flag_h);
        }
    }

    start_worker();
    return true;
}

void TextureAtlas::shutdown() {
    stop_worker();

    auto destroy = [](SDL_Texture*& tex) {
        if (tex) {
            SDL_DestroyTexture(tex);
            tex = nullptr;
        }
    };

    destroy(icon_settings);
    destroy(icon_controller);
    destroy(icon_play_offline);
    destroy(icon_replays);
    destroy(icon_player_settings);
    destroy(icon_roms_folder);
    destroy(icon_spectators);
    destroy(icon_arrow_left);
    destroy(icon_arrow_right);
    destroy(snes_banner);
    destroy(brand_wordmark);
    destroy(status_available);
    destroy(status_unavailable);
    destroy(logo_bsnes);
    destroy(logo_banner);

    for (auto& [code, tex] : m_flags) {
        destroy(tex);
    }
    m_flags.clear();

    for (auto& [stem, tex] : m_thumbnails) {
        destroy(tex);
    }
    m_thumbnails.clear();
    m_renderer = nullptr;
}

SDL_Texture* TextureAtlas::flag(const std::string& country_code) const {
    auto it = m_flags.find(country_code);
    return (it != m_flags.end()) ? it->second : nullptr;
}

namespace {

std::string sanitize_libretro_name(const std::string& name) {
    std::string out = name;
    for (char& ch : out) {
        switch (ch) {
            case '&': case '*': case '/': case ':': case '`':
            case '<': case '>': case '?': case '\\': case '|':
                ch = '_';
                break;
            default: break;
        }
    }
    return out;
}

std::string url_encode_utf8(const std::string& s) {
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out.append(buf);
        }
    }
    return out;
}

std::vector<std::string> build_libretro_stem_candidates(const std::string& stem) {
    std::vector<std::string> out;
    auto push_unique = [&](const std::string& s) {
        if (s.empty()) return;
        for (const auto& existing : out) {
            if (existing == s) return;
        }
        out.push_back(s);
    };

    auto add_the_variant = [&](const std::string& s) {
        push_unique(s);
        // No-Intro / Libretro moves leading "The " -> ", The" before " - " or " ("
        if (s.rfind("The ", 0) == 0 || s.rfind("the ", 0) == 0) {
            const std::string rest = s.substr(4);
            const auto dash = rest.find(" - ");
            const auto paren = rest.find(" (");
            size_t split = std::string::npos;
            if (dash != std::string::npos && paren != std::string::npos) split = std::min(dash, paren);
            else if (dash != std::string::npos) split = dash;
            else if (paren != std::string::npos) split = paren;
            if (split != std::string::npos) {
                push_unique(rest.substr(0, split) + ", The" + rest.substr(split));
            } else {
                push_unique(rest + ", The");
            }
        }
    };

    // Normalize underscores/extra spaces and strip [...] tags (e.g. [!], [T+Por], [h1])
    auto clean_brackets_and_spaces = [](const std::string& in) -> std::string {
        std::string tmp;
        tmp.reserve(in.size());
        bool in_bracket = false;
        for (char c : in) {
            if (c == '[') { in_bracket = true; continue; }
            if (c == ']') { in_bracket = false; continue; }
            if (!in_bracket) {
                tmp.push_back(c == '_' ? ' ' : c);
            }
        }
        std::string collapsed;
        collapsed.reserve(tmp.size());
        bool prev_space = true;
        for (char c : tmp) {
            if (c == ' ' || c == '\t') {
                if (!prev_space) {
                    collapsed.push_back(' ');
                    prev_space = true;
                }
            } else {
                collapsed.push_back(c);
                prev_space = false;
            }
        }
        while (!collapsed.empty() && collapsed.back() == ' ') collapsed.pop_back();
        return collapsed;
    };

    // Strip all (...) and [...] tags to get the bare game title
    auto strip_all_tags = [&](const std::string& in) -> std::string {
        std::string tmp;
        tmp.reserve(in.size());
        int paren_depth = 0;
        int bracket_depth = 0;
        for (char c : in) {
            if (c == '(') { ++paren_depth; continue; }
            if (c == ')') { if (paren_depth > 0) --paren_depth; continue; }
            if (c == '[') { ++bracket_depth; continue; }
            if (c == ']') { if (bracket_depth > 0) --bracket_depth; continue; }
            if (paren_depth == 0 && bracket_depth == 0) {
                tmp.push_back(c == '_' ? ' ' : c);
            }
        }
        return clean_brackets_and_spaces(tmp);
    };

    add_the_variant(stem);
    const std::string no_brackets = clean_brackets_and_spaces(stem);
    add_the_variant(no_brackets);

    const std::string base = strip_all_tags(stem);
    if (!base.empty()) {
        std::vector<std::string> bases;
        bases.push_back(base);
        if (base.rfind("The ", 0) == 0 || base.rfind("the ", 0) == 0) {
            const std::string rest = base.substr(4);
            const auto dash = rest.find(" - ");
            if (dash != std::string::npos) {
                bases.push_back(rest.substr(0, dash) + ", The" + rest.substr(dash));
            } else {
                bases.push_back(rest + ", The");
            }
        }
        static constexpr const char* kRegionSuffixes[] = {
            " (USA)",
            " (USA, Europe)",
            " (World)",
            " (Europe)",
            " (Japan)",
            " (Japan, USA) (En,Ja)",
            " (USA) (Rev 1)",
            " (USA) (Rev 2)"
        };
        for (const auto& b : bases) {
            for (const char* suf : kRegionSuffixes) {
                push_unique(b + suf);
            }
        }
    }
    return out;
}

std::string norm_thumb_key(const std::string& raw) {
    // Strip (...) and [...] tags and normalize common UTF-8 punctuation / Portuguese "e"
    std::string cleaned;
    cleaned.reserve(raw.size());
    int p_depth = 0;
    int b_depth = 0;
    for (size_t i = 0; i < raw.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        // Skip UTF-8 curly apostrophe (E2 80 99) and similar 3-byte punctuation
        if (c == 0xE2 && i + 2 < raw.size() && static_cast<unsigned char>(raw[i + 1]) == 0x80) {
            i += 2;
            continue;
        }
        if (c == '(') { ++p_depth; continue; }
        if (c == ')') { if (p_depth > 0) --p_depth; continue; }
        if (c == '[') { ++b_depth; continue; }
        if (c == ']') { if (b_depth > 0) --b_depth; continue; }
        if (p_depth == 0 && b_depth == 0) {
            if (std::isalnum(c)) cleaned.push_back(static_cast<char>(std::tolower(c)));
            else cleaned.push_back(' ');
        }
    }
    // Tokenize, drop articles like "the" and Portuguese "e" so "Joe e Mac 2" == "Joe & Mac 2"
    std::string out;
    size_t i = 0;
    while (i < cleaned.size()) {
        while (i < cleaned.size() && cleaned[i] == ' ') ++i;
        size_t j = i;
        while (j < cleaned.size() && cleaned[j] != ' ') ++j;
        if (j > i) {
            const std::string tok = cleaned.substr(i, j - i);
            if (tok != "the" && tok != "e") {
                out += tok;
            }
        }
        i = j;
    }
    return out;
}

std::string resolve_rom_thumb_alias(const std::string& key) {
    // Explicit aliases for ROM hacks, Portuguese-renamed ROMs, and alternate JP titles
    struct Alias { const char* match; const char* target_stem; bool prefix; };
    static constexpr Alias kAliases[] = {
        { "gooftroop",           "Goof Troop (USA)",                                         true  },
        { "ronaldinho",          "International Superstar Soccer Deluxe (USA)",              true  },
        { "futebolbrasileiro",   "International Superstar Soccer Deluxe (USA)",              true  },
        { "campeonatobrasileiro","International Superstar Soccer Deluxe (USA)",              true  },
        { "streetchaves",        "Street Fighter II (USA)",                                  true  },
        { "superchaveskart",     "Super Mario Kart (USA)",                                   true  },
        { "spawn",               "Todd McFarlane's Spawn - The Video Game (USA)",            true  },
        { "secretofthestars",    "Tecmo Secret of the Stars (USA)",                          true  },
        { "mahoukishirayearth",  "Magic Knight Rayearth (Japan)",                            true  },
        { "goemon2",             "Ganbare Goemon 2 - Kiteretsu Shougun Magginesu (Japan)",   true  },
        { "romancingsaga3",      "Romancing Sa-Ga 3 (Japan)",                                true  },
        { "neugier",             "Neugier - Umi to Kaze no Kodou (Japan)",                   true  },
        { "adventuresofhoura",   "Hourai Gakuen no Bouken! - Tenkousei Scramble (Japan)",    true  },
        { "pinocchio",           "Pinocchio (USA)",                                          true  },
        { "radicaldreamers",     "BS Radical Dreamers - Nusumenai Houseki (Japan)",          true  },
        { "coolyskunk",          "Cooly Skunk (Japan) (Proto)",                              true  },
        { "separationanxiety",   "Spider-Man and Venom - Separation Anxiety (USA)",          true  },
        { "arcadesrevenge",      "Spider-Man - X-Men - Arcade's Revenge (USA)",              true  },
        { "worldcupfrance98",    "International Superstar Soccer Deluxe (USA)",              true  },
        { "france98",            "International Superstar Soccer Deluxe (USA)",              true  },
        { "sonichedegehog",      "Speedy Gonzales - Los Gatos Bandidos (USA)",               true  },
        { "sonichedgehog",       "Speedy Gonzales - Los Gatos Bandidos (USA)",               true  },
        { "joemac2",             "Joe & Mac 2 - Lost in the Tropics (USA)",                  true  },
    };
    for (const auto& a : kAliases) {
        const std::string m(a.match);
        if (a.prefix) {
            if (key.find(m) != std::string::npos) return a.target_stem;
        } else {
            if (key == m) return a.target_stem;
        }
    }
    return {};
}

int region_priority(const std::string& filename) {
    if (filename.find("(USA)") != std::string::npos) return 0;
    if (filename.find("(USA, Europe)") != std::string::npos) return 1;
    if (filename.find("(World)") != std::string::npos) return 2;
    if (filename.find("(Europe)") != std::string::npos) return 3;
    if (filename.find("(Japan, USA)") != std::string::npos) return 4;
    if (filename.find("(Japan)") != std::string::npos) return 5;
    if (filename.find("(France)") != std::string::npos) return 6;
    if (filename.find("(Germany)") != std::string::npos) return 7;
    return 8;
}

std::string strip_brand_prefix(const std::string& key) {
    static constexpr const char* kPrefixes[] = {
        "disneys", "disney", "snes", "bs"
    };
    for (const char* p : kPrefixes) {
        const size_t pl = std::strlen(p);
        if (key.size() > pl + 4 && key.compare(0, pl, p) == 0) {
            return key.substr(pl);
        }
    }
    return key;
}

struct RemoteThumbIndex {
    bool fetched = false;
    std::unordered_map<std::string, std::string> exact; // norm_key -> "Named_Snaps/Exact Name.png"
    std::vector<std::pair<std::string, std::string>> all; // (norm_key, rel_path)
};

RemoteThumbIndex& get_remote_thumb_index() {
    static RemoteThumbIndex idx;
    return idx;
}

void ensure_remote_thumb_index_loaded() {
#ifdef _WIN32
    auto& idx = get_remote_thumb_index();
    if (idx.fetched) return;
    idx.fetched = true;

    HINTERNET hSession = WinHttpOpen(
        L"RollbackClient/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) return;
    WinHttpSetTimeouts(hSession, 10000, 10000, 10000, 20000);
    HINTERNET hConnect = WinHttpConnect(hSession, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return;
    }

    auto fetch_json = [&](const wchar_t* path) -> std::string {
        std::string body;
        HINTERNET hReq = WinHttpOpenRequest(
            hConnect, L"GET", path, nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE
        );
        if (!hReq) return body;
        const wchar_t* hdr = L"Accept: application/vnd.github+json\r\nUser-Agent: RollbackClient/1.0\r\n";
        if (WinHttpSendRequest(hReq, hdr, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hReq, nullptr)) {
            DWORD status = 0;
            DWORD ssz = sizeof(status);
            WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    const size_t old_sz = body.size();
                    body.resize(old_sz + avail);
                    DWORD read_bytes = 0;
                    if (!WinHttpReadData(hReq, body.data() + old_sz, avail, &read_bytes)) break;
                    body.resize(old_sz + read_bytes);
                }
            }
        }
        WinHttpCloseHandle(hReq);
        return body;
    };

    const std::string body = fetch_json(
        L"/repos/libretro-thumbnails/Nintendo_-_Super_Nintendo_Entertainment_System/git/trees/master?recursive=1");
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    if (body.empty()) return;

    // Index Named_Snaps (prio bonus 0), Named_Titles (bonus 20), Named_Boxarts (bonus 40)
    std::unordered_map<std::string, int> best_score;
    static constexpr struct { const char* needle; int prefix_len; int cat_bonus; } kCats[] = {
        { "\"path\":\"Named_Snaps/",   12, 0  },
        { "\"path\":\"Named_Titles/",  13, 20 },
        { "\"path\":\"Named_Boxarts/", 14, 40 },
    };
    for (const auto& cat : kCats) {
        const std::string needle = cat.needle;
        size_t pos = 0;
        while ((pos = body.find(needle, pos)) != std::string::npos) {
            const size_t start = pos + 8; // skip "path":"
            const size_t end = body.find('"', start);
            if (end == std::string::npos) break;
            pos = end + 1;
            const std::string rel = body.substr(start, end - start);
            if (rel.size() < static_cast<size_t>(cat.prefix_len + 5) || rel.substr(rel.size() - 4) != ".png") continue;
            const std::string fname = rel.substr(static_cast<size_t>(cat.prefix_len));
            const std::string key = norm_thumb_key(fname.substr(0, fname.size() - 4));
            if (key.empty()) continue;
            const int score = cat.cat_bonus + region_priority(fname);
            auto it = best_score.find(key);
            if (it == best_score.end() || score < it->second) {
                best_score[key] = score;
                idx.exact[key] = rel;
            }
            if (cat.cat_bonus == 0) {
                idx.all.emplace_back(key, rel);
            }
        }
    }
#endif
}

std::string lookup_remote_thumb_path(const std::string& rom_stem) {
    ensure_remote_thumb_index_loaded();
    const auto& idx = get_remote_thumb_index();
    const std::string key = norm_thumb_key(rom_stem);
    if (key.empty()) return {};
    auto it = idx.exact.find(key);
    if (it != idx.exact.end()) return it->second;

    // Try stripping common brand prefixes (e.g. "Disney's Pinocchio" -> "Pinocchio", "BS Legend of Zelda" -> "Legend of Zelda")
    const std::string no_brand = strip_brand_prefix(key);
    if (no_brand != key) {
        auto bit = idx.exact.find(no_brand);
        if (bit != idx.exact.end()) return bit->second;
    }

    // Prefix match handles truncated ROM filenames across ALL regions (USA, Europe, Japan, France...)
    auto try_prefix = [&](const std::string& q) -> std::string {
        if (q.size() < 7) return {};
        std::string best_path;
        int best_prio = 999;
        size_t best_len = SIZE_MAX;
        for (const auto& [k, rel] : idx.all) {
            bool match = (k.size() >= q.size() && k.compare(0, q.size(), q) == 0);
            if (!match && q.size() >= 12 && k.size() >= 10 && q.compare(0, k.size(), k) == 0) {
                match = true;
            }
            if (match) {
                const int p = region_priority(rel);
                if (p < best_prio || (p == best_prio && k.size() < best_len)) {
                    best_prio = p;
                    best_len = k.size();
                    best_path = rel;
                }
            }
        }
        return best_path;
    };

    if (auto p = try_prefix(key); !p.empty()) return p;
    if (no_brand != key) {
        if (auto p = try_prefix(no_brand); !p.empty()) return p;
    }
    return {};
}

bool download_libretro_png(const std::string& rom_stem, const std::filesystem::path& out_path) {
#ifdef _WIN32
    HINTERNET hSession = WinHttpOpen(
        L"RollbackClient/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) return false;

    HINTERNET hConnect = WinHttpConnect(hSession, L"raw.githubusercontent.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    auto fetch_rel = [&](const std::string& rel_cat_and_file) -> bool {
        const auto slash = rel_cat_and_file.find('/');
        if (slash == std::string::npos) return false;
        const std::string cat = rel_cat_and_file.substr(0, slash);
        const std::string fname = rel_cat_and_file.substr(slash + 1);
        const std::string path_utf8 =
            "/libretro-thumbnails/Nintendo_-_Super_Nintendo_Entertainment_System/master/" +
            cat + "/" + url_encode_utf8(fname);
        const std::wstring wpath(path_utf8.begin(), path_utf8.end());
        HINTERNET hReq = WinHttpOpenRequest(
            hConnect, L"GET", wpath.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE | WINHTTP_FLAG_ESCAPE_DISABLE
        );
        if (!hReq) return false;
        bool got = false;
        if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hReq, nullptr)) {
            DWORD status = 0;
            DWORD status_sz = sizeof(status);
            WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                std::vector<char> body;
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    const size_t old_sz = body.size();
                    body.resize(old_sz + avail);
                    DWORD read_bytes = 0;
                    if (!WinHttpReadData(hReq, body.data() + old_sz, avail, &read_bytes)) break;
                    body.resize(old_sz + read_bytes);
                }
                if (body.size() >= 8 &&
                    static_cast<unsigned char>(body[0]) == 0x89 &&
                    body[1] == 'P' && body[2] == 'N' && body[3] == 'G') {
                    std::error_code ec;
                    std::filesystem::create_directories(out_path.parent_path(), ec);
                    const auto tmp = out_path.string() + ".tmp";
                    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
                    if (ofs.is_open()) {
                        ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
                        ofs.close();
                        std::filesystem::rename(tmp, out_path, ec);
                        got = !ec;
                    }
                }
            }
        }
        WinHttpCloseHandle(hReq);
        return got;
    };

    bool ok = false;
    // 0. Check explicit alias for hacks / Portuguese-renamed ROMs / alternate JP titles
    const std::string alias_stem = resolve_rom_thumb_alias(norm_thumb_key(rom_stem));
    if (!alias_stem.empty()) {
        const std::string alias_rel = lookup_remote_thumb_path(alias_stem);
        if (!alias_rel.empty()) {
            ok = fetch_rel(alias_rel);
        }
        if (!ok) {
            static constexpr const char* kCategories[] = { "Named_Snaps", "Named_Titles", "Named_Boxarts" };
            for (const char* cat : kCategories) {
                if (fetch_rel(std::string(cat) + "/" + sanitize_libretro_name(alias_stem) + ".png")) {
                    ok = true;
                    break;
                }
            }
        }
    }
    // 1. Exact/fuzzy match against the official Libretro SNES file tree (single fast API fetch!)
    if (!ok) {
        const std::string indexed_rel = lookup_remote_thumb_path(rom_stem);
        if (!indexed_rel.empty()) {
            ok = fetch_rel(indexed_rel);
        }
    }

    // 2. Fallback to direct candidate guesses if the tree index didn't match or API was unreachable
    if (!ok) {
        const auto stem_candidates = build_libretro_stem_candidates(rom_stem);
        static constexpr const char* kCategories[] = { "Named_Snaps", "Named_Titles", "Named_Boxarts" };
        for (const auto& candidate : stem_candidates) {
            const std::string fname = sanitize_libretro_name(candidate) + ".png";
            for (const char* cat : kCategories) {
                if (fetch_rel(std::string(cat) + "/" + fname)) {
                    ok = true;
                    break;
                }
            }
            if (ok) break;
        }
    }

    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
#else
    (void)rom_stem;
    (void)out_path;
    return false;
#endif
}

} // namespace

void TextureAtlas::start_worker() {
    stop_worker();
    m_stop_worker = false;
    m_dl_thread = std::thread([this]() {
        for (;;) {
            std::string stem;
            {
                std::unique_lock<std::mutex> lock(m_dl_mutex);
                m_dl_cv.wait(lock, [this]() { return m_stop_worker || !m_dl_queue.empty(); });
                if (m_stop_worker) break;
                stem = std::move(m_dl_queue.front());
                m_dl_queue.pop_front();
            }
            const std::filesystem::path out_path =
                std::filesystem::path("assets") / "thumbnails" / "bsnes" / (stem + ".png");
            if (download_libretro_png(stem, out_path)) {
                std::lock_guard<std::mutex> lock(m_dl_mutex);
                m_dl_ready[stem] = out_path.string();
            }
        }
    });
}

void TextureAtlas::stop_worker() {
    m_stop_worker = true;
    m_dl_cv.notify_all();
    if (m_dl_thread.joinable()) {
        m_dl_thread.join();
    }
    std::lock_guard<std::mutex> lock(m_dl_mutex);
    m_dl_queue.clear();
    m_dl_attempted.clear();
    m_dl_ready.clear();
}

SDL_Texture* TextureAtlas::thumbnail(const std::string& rom_stem) const {
    if (!m_renderer || rom_stem.empty()) return nullptr;
    {
        std::lock_guard<std::mutex> lock(m_dl_mutex);
        auto rit = m_dl_ready.find(rom_stem);
        if (rit != m_dl_ready.end()) {
            const std::string ready_path = std::move(rit->second);
            m_dl_ready.erase(rit);
            SDL_Texture* tex = const_cast<TextureAtlas*>(this)->load_png(m_renderer, ready_path.c_str());
            if (tex) {
                m_thumbnails[rom_stem] = tex;
                return tex;
            }
        }
    }

    auto it = m_thumbnails.find(rom_stem);
    if (it != m_thumbnails.end()) {
        return it->second;
    }

    SDL_Texture* tex = nullptr;
    for (const auto& cand : build_libretro_stem_candidates(rom_stem)) {
        const std::string p1 = "assets/thumbnails/bsnes/" + cand + ".png";
        const std::string p2 = "../assets/thumbnails/bsnes/" + cand + ".png";
        tex = const_cast<TextureAtlas*>(this)->load_png(m_renderer, p1.c_str());
        if (!tex) {
            tex = const_cast<TextureAtlas*>(this)->load_png(m_renderer, p2.c_str());
        }
        if (tex) break;
    }
    if (tex) {
        m_thumbnails.emplace(rom_stem, tex);
        return tex;
    }

    // Normalized local cache lookup (matches case-insensitively, ignores punctuation & "The")
    {
        static bool local_indexed = false;
        static std::unordered_map<std::string, std::string> local_map;
        if (!local_indexed) {
            local_indexed = true;
            std::error_code ec;
            for (const char* dir_str : {"assets/thumbnails/bsnes", "../assets/thumbnails/bsnes"}) {
                if (!std::filesystem::exists(dir_str, ec)) continue;
                for (const auto& entry : std::filesystem::directory_iterator(dir_str, ec)) {
                    if (!entry.is_regular_file(ec)) continue;
                    if (entry.path().extension() != ".png") continue;
                    const std::string k = norm_thumb_key(entry.path().stem().string());
                    if (!k.empty() && local_map.find(k) == local_map.end()) {
                        local_map[k] = entry.path().string();
                    }
                }
            }
        }
        const std::string nk = norm_thumb_key(rom_stem);
        auto try_local_key = [&](const std::string& k_query) -> SDL_Texture* {
            if (k_query.empty()) return nullptr;
            auto lit = local_map.find(k_query);
            if (lit == local_map.end() && k_query.size() >= 10) {
                for (const auto& [k, path] : local_map) {
                    if (k.size() >= k_query.size() && k.compare(0, k_query.size(), k_query) == 0) {
                        lit = local_map.find(k);
                        break;
                    }
                }
            }
            if (lit != local_map.end()) {
                return const_cast<TextureAtlas*>(this)->load_png(m_renderer, lit->second.c_str());
            }
            return nullptr;
        };
        const std::string alias_stem = resolve_rom_thumb_alias(nk);
        if (!alias_stem.empty()) {
            const std::string ap1 = "assets/thumbnails/bsnes/" + alias_stem + ".png";
            const std::string ap2 = "../assets/thumbnails/bsnes/" + alias_stem + ".png";
            tex = const_cast<TextureAtlas*>(this)->load_png(m_renderer, ap1.c_str());
            if (!tex) tex = const_cast<TextureAtlas*>(this)->load_png(m_renderer, ap2.c_str());
            if (!tex) tex = try_local_key(norm_thumb_key(alias_stem));
        }
        if (!tex) {
            tex = try_local_key(nk);
        }
        if (tex) {
            m_thumbnails.emplace(rom_stem, tex);
            return tex;
        }
    }

    // Cache negative lookup so we don't re-probe disk every frame;
    // m_dl_ready (checked above) will overwrite this entry if the background fetch succeeds.
    m_thumbnails.emplace(rom_stem, nullptr);

    // Queue background fetch from Libretro thumbnails CDN
    {
        std::lock_guard<std::mutex> lock(m_dl_mutex);
        if (m_dl_attempted.insert(rom_stem).second) {
            m_dl_queue.push_back(rom_stem);
            m_dl_cv.notify_one();
        }
    }
    return nullptr;
}

SDL_Texture* TextureAtlas::load_png(SDL_Renderer* renderer, const char* path) {
    int w = 0;
    int h = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load(path, &w, &h, &channels, 4);
    if (!pixels) {
        return nullptr;
    }

    SDL_Texture* tex = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_RGBA32,
        SDL_TEXTUREACCESS_STATIC,
        w,
        h
    );
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_UpdateTexture(tex, nullptr, pixels, w * 4);
    }
    stbi_image_free(pixels);
    return tex;
}

SDL_Texture* TextureAtlas::create_argb_texture(SDL_Renderer* renderer, const uint32_t* pixels, int w, int h) {
    if (!pixels || w <= 0 || h <= 0) {
        return nullptr;
    }
    SDL_Texture* tex = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STATIC,
        w,
        h
    );
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_UpdateTexture(tex, nullptr, pixels, w * static_cast<int>(sizeof(uint32_t)));
    }
    return tex;
}

} // namespace client::ui
