#include "core/SpeedrunStore.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace client::core {

std::filesystem::path speedruns_file_path() {
#ifdef _WIN32
    char exe_buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameA(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(exe_buf).parent_path() / "speedruns.json";
    }
#endif
    return std::filesystem::path("speedruns.json");
}

bool load_speedruns(std::vector<ui::SpeedrunEntry>& out) {
    out.clear();
    const auto path = speedruns_file_path();
    std::ifstream in(path);
    if (!in.is_open()) {
        return false;
    }

    try {
        nlohmann::json j;
        in >> j;
        if (!j.is_array()) {
            return false;
        }
        for (const auto& item : j) {
            if (!item.is_object()) continue;
            ui::SpeedrunEntry e;
            e.id = item.value("id", std::string{});
            e.game = item.value("game", std::string{});
            e.category = item.value("category", std::string{"Any%"});
            e.runner = item.value("runner", std::string{});
            e.country = item.value("country", std::string{"BR"});
            e.time_ms = item.value("time_ms", static_cast<uint64_t>(0));
            e.recorded_at = item.value("recorded_at", std::string{});
            e.notes = item.value("notes", std::string{});
            if (!e.game.empty() && e.time_ms > 0) {
                if (e.id.empty()) {
                    e.id = generate_speedrun_id();
                }
                out.push_back(std::move(e));
            }
        }
        return true;
    } catch (...) {
        out.clear();
        return false;
    }
}

bool save_speedruns(const std::vector<ui::SpeedrunEntry>& entries) {
    const auto path = speedruns_file_path();
    nlohmann::json j = nlohmann::json::array();
    for (const auto& e : entries) {
        j.push_back({
            {"id", e.id},
            {"game", e.game},
            {"category", e.category},
            {"runner", e.runner},
            {"country", e.country},
            {"time_ms", e.time_ms},
            {"recorded_at", e.recorded_at},
            {"notes", e.notes}
        });
    }

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << j.dump(2);
    return out.good();
}

std::string format_run_time_ms(uint64_t ms) {
    const uint64_t total_sec = ms / 1000ULL;
    const uint64_t millis = ms % 1000ULL;
    const uint64_t hours = total_sec / 3600ULL;
    const uint64_t mins = (total_sec % 3600ULL) / 60ULL;
    const uint64_t secs = total_sec % 60ULL;

    char buf[32];
    if (hours > 0) {
        std::snprintf(buf, sizeof(buf), "%llu:%02llu:%02llu.%03llu",
            static_cast<unsigned long long>(hours),
            static_cast<unsigned long long>(mins),
            static_cast<unsigned long long>(secs),
            static_cast<unsigned long long>(millis));
    } else {
        std::snprintf(buf, sizeof(buf), "%02llu:%02llu.%03llu",
            static_cast<unsigned long long>(mins),
            static_cast<unsigned long long>(secs),
            static_cast<unsigned long long>(millis));
    }
    return buf;
}

bool parse_run_time_ms(const std::string& text, uint64_t& out_ms) {
    std::string trimmed;
    for (char c : text) {
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            trimmed.push_back(c);
        }
    }
    if (trimmed.empty()) return false;

    // Normalize comma decimal separator (common in PT/ES) to dot
    for (char& c : trimmed) {
        if (c == ',') c = '.';
    }

    // Split optional fractional seconds
    std::string main_part = trimmed;
    uint64_t millis = 0;
    const size_t dot_pos = trimmed.find('.');
    if (dot_pos != std::string::npos) {
        if (trimmed.find('.', dot_pos + 1) != std::string::npos) return false;
        main_part = trimmed.substr(0, dot_pos);
        std::string frac = trimmed.substr(dot_pos + 1);
        if (frac.empty() || frac.size() > 3) return false;
        for (char c : frac) {
            if (c < '0' || c > '9') return false;
        }
        while (frac.size() < 3) frac.push_back('0');
        millis = static_cast<uint64_t>(std::stoull(frac));
    }

    // Split main_part by ':'
    std::vector<uint64_t> parts;
    size_t start = 0;
    while (start <= main_part.size()) {
        const size_t colon = main_part.find(':', start);
        const std::string seg = (colon == std::string::npos)
            ? main_part.substr(start)
            : main_part.substr(start, colon - start);
        if (seg.empty()) return false;
        for (char c : seg) {
            if (c < '0' || c > '9') return false;
        }
        try {
            parts.push_back(static_cast<uint64_t>(std::stoull(seg)));
        } catch (...) {
            return false;
        }
        if (colon == std::string::npos) break;
        start = colon + 1;
    }

    uint64_t total_sec = 0;
    if (parts.size() == 1) {
        total_sec = parts[0];
    } else if (parts.size() == 2) {
        if (parts[1] >= 60) return false;
        total_sec = parts[0] * 60ULL + parts[1];
    } else if (parts.size() == 3) {
        if (parts[1] >= 60 || parts[2] >= 60) return false;
        total_sec = parts[0] * 3600ULL + parts[1] * 60ULL + parts[2];
    } else {
        return false;
    }

    const uint64_t result = total_sec * 1000ULL + millis;
    if (result == 0) return false;
    out_ms = result;
    return true;
}

std::string current_timestamp_str() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M");
    return oss.str();
}

std::string generate_speedrun_id() {
    const auto ticks = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );
    static thread_local std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<uint32_t> dist(0, 0xFFFFu);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "sr_%llx_%04x",
        static_cast<unsigned long long>(ticks & 0xFFFFFFFFULL),
        static_cast<unsigned int>(dist(rng)));
    return buf;
}

} // namespace client::core
