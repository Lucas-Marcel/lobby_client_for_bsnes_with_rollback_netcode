#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace client::core {

struct EmulatorConfig {
    std::string id;
    std::string name;
    std::string executable_path;
    std::string roms_dir;
    std::string rom_extensions; // Comma-separated, e.g. ".sfc,.smc,.zip"
    std::string offline_args = "\"{rom}\"";
    std::string host_args    = "\"{rom}\" --host --port {local_port} --delay {delay}";
    std::string join_args    = "\"{rom}\" --join {remote_ip}:{remote_port} --delay {delay}";
    bool is_builtin = false;
};

struct NetplayLaunchParams {
    bool is_host = true;
    std::string rom_path;
    std::string remote_ip = "127.0.0.1";
    int local_port = 7000;
    int remote_port = 7001;
    int delay_frames = 2;
    int runahead_frames = -1; // -1 = settings.bml, >=0 = explicit 0..3 override
    int format = 0;
    std::string mode;
    std::string server_host;
    std::string p1_name;
    std::string p2_name;
    bool spectate_mode = false;
    std::string viewer_name;
    std::string replay_out_path;
    std::string match_detect_args;
};

/// Manages registered emulators (bsnes, MAME, custom), persists them to JSON,
/// scans ROM directories, and launches emulator processes.
class EmulatorRegistry {
public:
    EmulatorRegistry();

    bool load(const std::string& json_path = "emulators.json");
    bool save(const std::string& json_path = "emulators.json") const;

    const std::vector<EmulatorConfig>& emulators() const { return m_emulators; }
    std::vector<EmulatorConfig>& emulators_mut() { return m_emulators; }

    void add_emulator(const EmulatorConfig& cfg);
    bool remove_emulator(const std::string& id);
    const EmulatorConfig* find_by_id(const std::string& id) const;

    /// Scans `cfg.roms_dir` for files matching `cfg.rom_extensions` (non-blocking, cached with background refresh).
    std::vector<std::string> scan_roms(const EmulatorConfig& cfg) const;

    /// Forces the next `scan_roms` call to refresh in the background.
    void invalidate_rom_cache(const std::string& emu_id = "") const;

    /// Launches an emulator process offline with the selected ROM.
    /// If `out_process_handle` is non-null on Windows, receives the spawned process HANDLE.
    bool launch_offline(
        const EmulatorConfig& cfg,
        const std::string& rom_path,
        std::string& out_error,
        void** out_process_handle = nullptr,
        const std::string& extra_args = ""
    ) const;

    /// Launches an emulator process in netplay host/join mode.
    /// If `out_process_handle` is non-null on Windows, receives the spawned process HANDLE.
    bool launch_netplay(
        const EmulatorConfig& cfg,
        const NetplayLaunchParams& params,
        std::string& out_error,
        void** out_process_handle = nullptr
    ) const;

    /// Finds a ROM path in `cfg.roms_dir` matching `game_name` (by filename or stem).
    std::string find_rom_for_game(const EmulatorConfig& cfg, const std::string& game_name) const;

    /// Returns true if a ROM matching `game_name` (or direct file path) exists on disk.
    bool has_rom_for_game(const EmulatorConfig& cfg, const std::string& game_name, std::string* out_path = nullptr) const;

    /// Computes cached CRC-32 hex hash of the resolved ROM (stripping 512-byte copier header on .sfc/.smc).
    std::string compute_rom_hash(const EmulatorConfig& cfg, const std::string& path_or_name) const;

    /// Validates that the ROM exists, has a supported extension for `cfg`, passes header/size sanity checks,
    /// and (when `expected_hash` is non-empty) matches `expected_hash`.
    bool is_rom_compatible(
        const EmulatorConfig& cfg,
        const std::string& path_or_name,
        std::string* out_reason = nullptr,
        const std::string& expected_hash = ""
    ) const;

    /// Returns true if the spawned process handle has exited (and closes the handle).
    static bool poll_process_exited(void*& process_handle);

private:
    void populate_defaults();
    std::string expand_args(const std::string& tmpl, const NetplayLaunchParams& params) const;
    bool spawn_process(
        const std::string& exe_path,
        const std::string& args,
        std::string& out_error,
        void** out_process_handle = nullptr
    ) const;

    struct CachedRomHash {
        uintmax_t size = 0;
        long long mtime = 0;
        std::string hash;
    };
    struct ScanCacheState;
    std::vector<EmulatorConfig> m_emulators;
    mutable std::unordered_map<std::string, CachedRomHash> m_rom_hash_cache;
    std::shared_ptr<ScanCacheState> m_scan_cache;
};

} // namespace client::core
