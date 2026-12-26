#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "ui/LobbyState.hpp"

namespace client::core {

/// Returns the path to speedruns.json placed next to the executable (same convention as profile.json).
std::filesystem::path speedruns_file_path();

/// Loads local speedrun records from disk. Returns true if a file was read cleanly.
bool load_speedruns(std::vector<ui::SpeedrunEntry>& out);

/// Persists local speedrun records to disk as JSON.
bool save_speedruns(const std::vector<ui::SpeedrunEntry>& entries);

/// Formats a duration in milliseconds as MM:SS.mmm (or HH:MM:SS.mmm when >= 1 hour).
std::string format_run_time_ms(uint64_t ms);

/// Parses a duration string ("SS.mmm", "MM:SS", "MM:SS.mmm", "HH:MM:SS.mmm") into milliseconds.
bool parse_run_time_ms(const std::string& text, uint64_t& out_ms);

/// Returns a local timestamp formatted as "YYYY-MM-DD HH:MM".
std::string current_timestamp_str();

/// Generates a lightweight unique ID for a new speedrun entry.
std::string generate_speedrun_id();

} // namespace client::core
