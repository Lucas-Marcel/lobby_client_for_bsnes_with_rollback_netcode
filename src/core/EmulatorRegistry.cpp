#include "core/EmulatorRegistry.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace client::core {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::vector<std::string> split_extensions(const std::string& csv) {
    std::vector<std::string> exts;
    std::stringstream ss(csv);
    std::string item;
    while (std::getline(ss, item, ',')) {
        // Trim whitespace
        const auto first = item.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        const auto last = item.find_last_not_of(" \t");
        std::string ext = to_lower_ascii(item.substr(first, last - first + 1));
        if (!ext.empty() && ext[0] != '.') {
            ext.insert(ext.begin(), '.');
        }
        exts.push_back(std::move(ext));
    }
    return exts;
}

void replace_all(std::string& str, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = str.find(from, pos)) != std::string::npos) {
        str.replace(pos, from.length(), to);
        pos += to.length();
    }
}

#ifdef _WIN32
std::wstring utf8_to_wide_emu(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.pop_back();
    return w;
}
#endif

fs::path get_self_exe_dir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return fs::path(std::wstring(buf, len)).parent_path();
    }
#endif
    return fs::current_path();
}

std::string find_bsnes_executable() {
    const fs::path exe_dir = get_self_exe_dir();
    const fs::path parent_dir = exe_dir.parent_path();
    const std::initializer_list<fs::path> candidates = {
        exe_dir / "emulators" / "bsnes-netplay" / "bsnes" / "out" / "bsnes.exe",
        parent_dir / "emulators" / "bsnes-netplay" / "bsnes" / "out" / "bsnes.exe",
        exe_dir / "emulators" / "bsnes" / "bsnes.exe",
        exe_dir / "bsnes.exe",
        "emulators\\bsnes-netplay\\bsnes\\out\\bsnes.exe",
        "..\\emulators\\bsnes-netplay\\bsnes\\out\\bsnes.exe",
        "bsnes.exe"
    };
    std::error_code ec;
    for (const auto& c : candidates) {
        if (!c.empty() && fs::exists(c, ec)) {
            return fs::weakly_canonical(c, ec).string();
        }
    }
#ifdef _WIN32
    char found[MAX_PATH]{};
    if (SearchPathA(nullptr, "bsnes.exe", nullptr, MAX_PATH, found, nullptr) > 0) {
        return std::string(found);
    }
#endif
    return "";
}

std::string find_bsnes_roms_dir() {
    const fs::path exe_dir = get_self_exe_dir();
    const fs::path parent_dir = exe_dir.parent_path();
    const std::initializer_list<fs::path> candidates = {
        exe_dir / "roms" / "bsnes",
        parent_dir / "roms" / "bsnes",
        exe_dir / "roms",
        "roms\\bsnes",
        "..\\roms\\bsnes",
        "roms"
    };
    std::error_code ec;
    for (const auto& c : candidates) {
        if (!c.empty() && fs::exists(c, ec) && fs::is_directory(c, ec)) {
            return fs::weakly_canonical(c, ec).string();
        }
    }
    return "";
}

struct CachedRomScan {
    std::string roms_dir;
    std::string rom_extensions;
    std::vector<std::string> files;
    std::chrono::steady_clock::time_point last_scan{};
    bool scanning = false;
};

std::vector<std::string> scan_roms_sync(const std::string& roms_dir, const std::string& rom_extensions) {
    std::vector<std::string> results;
    if (roms_dir.empty()) {
        return results;
    }

    std::error_code ec;
    const fs::path dir(roms_dir);
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
        return results;
    }

    const auto exts = split_extensions(rom_extensions);
    for (const auto& entry : fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = to_lower_ascii(entry.path().extension().string());
        if (exts.empty() || std::find(exts.begin(), exts.end(), ext) != exts.end()) {
            results.push_back(entry.path().string());
        }
    }
    std::sort(results.begin(), results.end());
    return results;
}

} // namespace

struct EmulatorRegistry::ScanCacheState {
    std::mutex mtx;
    std::unordered_map<std::string, CachedRomScan> entries;
};

EmulatorRegistry::EmulatorRegistry()
    : m_scan_cache(std::make_shared<ScanCacheState>()) {
    populate_defaults();
}

void EmulatorRegistry::populate_defaults() {
    m_emulators.clear();

    EmulatorConfig bsnes;
    bsnes.id = "bsnes";
    bsnes.name = "bsnes-netplay (SNES)";
    bsnes.executable_path = find_bsnes_executable();
    bsnes.roms_dir = find_bsnes_roms_dir();
    bsnes.rom_extensions = ".sfc,.smc,.zip";
    bsnes.offline_args = "\"{rom}\" --fullscreen";
    bsnes.host_args = "\"{rom}\" --netplay-host={local_port} --netplay-peer={remote_ip}:{remote_port} --netplay-delay={delay} --fullscreen";
    bsnes.join_args = "\"{rom}\" --netplay-join={local_port} --netplay-peer={remote_ip}:{remote_port} --netplay-delay={delay} --fullscreen";
    bsnes.is_builtin = true;
    m_emulators.push_back(std::move(bsnes));
}

bool EmulatorRegistry::load(const std::string& json_path) {
    std::ifstream ifs(json_path);
    if (!ifs.is_open()) {
        populate_defaults();
        save(json_path);
        return false;
    }

    try {
        nlohmann::json j;
        ifs >> j;
        if (!j.is_array()) {
            populate_defaults();
            return false;
        }

        m_emulators.clear();
        for (const auto& item : j) {
            EmulatorConfig cfg;
            cfg.id              = item.value("id", "");
            cfg.name            = item.value("name", cfg.id);
            cfg.executable_path = item.value("executable_path", "");
            cfg.roms_dir        = item.value("roms_dir", "");
            cfg.rom_extensions  = item.value("rom_extensions", ".zip");
            cfg.offline_args    = item.value("offline_args", "\"{rom}\"");
            cfg.host_args       = item.value("host_args", "\"{rom}\"");
            cfg.join_args       = item.value("join_args", "\"{rom}\"");
            cfg.is_builtin      = item.value("is_builtin", false);
            if (cfg.id == "bsnes") {
                replace_all(cfg.offline_args, " --fullscreen", "");
                replace_all(cfg.host_args, " --fullscreen", "");
                replace_all(cfg.join_args, " --fullscreen", "");
                std::error_code ec;
                if (cfg.executable_path.empty() || !fs::exists(cfg.executable_path, ec)) {
                    const std::string resolved = find_bsnes_executable();
                    if (!resolved.empty()) cfg.executable_path = resolved;
                }
                if (cfg.roms_dir.empty() || !fs::exists(cfg.roms_dir, ec)) {
                    const std::string resolved_roms = find_bsnes_roms_dir();
                    if (!resolved_roms.empty()) cfg.roms_dir = resolved_roms;
                }
                if (cfg.offline_args.find("--fullscreen") == std::string::npos) cfg.offline_args += " --fullscreen";
                if (cfg.host_args.find("--fullscreen") == std::string::npos) cfg.host_args += " --fullscreen";
                if (cfg.join_args.find("--fullscreen") == std::string::npos) cfg.join_args += " --fullscreen";
            }
            if (!cfg.id.empty()) {
                m_emulators.push_back(std::move(cfg));
            }
        }
        if (m_emulators.empty()) {
            populate_defaults();
        }
        return true;
    } catch (...) {
        populate_defaults();
        return false;
    }
}

bool EmulatorRegistry::save(const std::string& json_path) const {
    nlohmann::json j = nlohmann::json::array();
    for (const auto& cfg : m_emulators) {
        j.push_back({
            {"id", cfg.id},
            {"name", cfg.name},
            {"executable_path", cfg.executable_path},
            {"roms_dir", cfg.roms_dir},
            {"rom_extensions", cfg.rom_extensions},
            {"offline_args", cfg.offline_args},
            {"host_args", cfg.host_args},
            {"join_args", cfg.join_args},
            {"is_builtin", cfg.is_builtin}
        });
    }

    std::ofstream ofs(json_path, std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs << j.dump(2) << '\n';
    return true;
}

void EmulatorRegistry::add_emulator(const EmulatorConfig& cfg) {
    for (auto& existing : m_emulators) {
        if (existing.id == cfg.id) {
            existing = cfg;
            return;
        }
    }
    m_emulators.push_back(cfg);
}

bool EmulatorRegistry::remove_emulator(const std::string& id) {
    auto it = std::remove_if(m_emulators.begin(), m_emulators.end(), [&](const EmulatorConfig& c) {
        return c.id == id && !c.is_builtin;
    });
    if (it == m_emulators.end()) {
        return false;
    }
    m_emulators.erase(it, m_emulators.end());
    return true;
}

const EmulatorConfig* EmulatorRegistry::find_by_id(const std::string& id) const {
    for (const auto& cfg : m_emulators) {
        if (cfg.id == id) {
            return &cfg;
        }
    }
    return nullptr;
}

void EmulatorRegistry::invalidate_rom_cache(const std::string& emu_id) const {
    if (!m_scan_cache) return;
    std::lock_guard<std::mutex> lk(m_scan_cache->mtx);
    if (emu_id.empty()) {
        for (auto& [k, entry] : m_scan_cache->entries) {
            entry.last_scan = {};
        }
    } else {
        auto it = m_scan_cache->entries.find(emu_id);
        if (it != m_scan_cache->entries.end()) {
            it->second.last_scan = {};
        }
    }
}

std::vector<std::string> EmulatorRegistry::scan_roms(const EmulatorConfig& cfg) const {
    if (cfg.roms_dir.empty() || !m_scan_cache) {
        return {};
    }

    const std::string key = cfg.id.empty() ? cfg.roms_dir : cfg.id;
    const auto now = std::chrono::steady_clock::now();

    std::vector<std::string> cached;
    bool need_spawn = false;
    {
        std::lock_guard<std::mutex> lk(m_scan_cache->mtx);
        auto& entry = m_scan_cache->entries[key];
        if (entry.roms_dir != cfg.roms_dir || entry.rom_extensions != cfg.rom_extensions) {
            entry.roms_dir = cfg.roms_dir;
            entry.rom_extensions = cfg.rom_extensions;
            entry.files.clear();
            entry.last_scan = {};
        }
        const bool expired = (entry.last_scan.time_since_epoch().count() == 0) ||
                             (std::chrono::duration_cast<std::chrono::seconds>(now - entry.last_scan).count() >= 5);
        if (expired && !entry.scanning) {
            entry.scanning = true;
            need_spawn = true;
        }
        cached = entry.files;
    }

    if (need_spawn) {
        auto cache = m_scan_cache;
        const std::string dir_str = cfg.roms_dir;
        const std::string exts_str = cfg.rom_extensions;
        std::thread([cache, key, dir_str, exts_str]() {
            auto scanned = scan_roms_sync(dir_str, exts_str);
            std::lock_guard<std::mutex> lk(cache->mtx);
            auto& entry = cache->entries[key];
            if (entry.roms_dir == dir_str && entry.rom_extensions == exts_str) {
                entry.files = std::move(scanned);
                entry.last_scan = std::chrono::steady_clock::now();
            }
            entry.scanning = false;
        }).detach();
    }

    return cached;
}

bool EmulatorRegistry::launch_offline(
    const EmulatorConfig& cfg,
    const std::string& rom_path,
    std::string& out_error,
    void** out_process_handle,
    const std::string& extra_args
) const {
    if (rom_path.empty()) {
        return spawn_process(cfg.executable_path, extra_args, out_error, out_process_handle);
    }
    NetplayLaunchParams params;
    params.rom_path = rom_path;
    std::string args = expand_args(cfg.offline_args, params);
    if (!extra_args.empty()) {
        args += " " + extra_args;
    }
    return spawn_process(cfg.executable_path, args, out_error, out_process_handle);
}

bool EmulatorRegistry::launch_netplay(
    const EmulatorConfig& cfg,
    const NetplayLaunchParams& params,
    std::string& out_error,
    void** out_process_handle
) const {
    auto sanitize_arg = [](const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c != '"' && c != '\r' && c != '\n') out.push_back(c);
        }
        return out;
    };
    std::string args;
    if (params.spectate_mode) {
        args = "\"" + sanitize_arg(params.rom_path) + "\" --netplay-spectate";
        if (!params.p1_name.empty()) args += " --netplay-p1=\"" + sanitize_arg(params.p1_name) + "\"";
        if (!params.p2_name.empty()) args += " --netplay-p2=\"" + sanitize_arg(params.p2_name) + "\"";
        if (!params.server_host.empty()) args += " --netplay-server=" + sanitize_arg(params.server_host);
        if (!params.viewer_name.empty()) args += " --netplay-viewer=\"" + sanitize_arg(params.viewer_name) + "\"";
        return spawn_process(cfg.executable_path, args, out_error, out_process_handle);
    }
    const std::string& tmpl = params.is_host ? cfg.host_args : cfg.join_args;
    args = expand_args(tmpl, params);
    if (cfg.id == "bsnes") {
        if (!params.p1_name.empty()) args += " --netplay-p1=\"" + sanitize_arg(params.p1_name) + "\"";
        if (!params.p2_name.empty()) args += " --netplay-p2=\"" + sanitize_arg(params.p2_name) + "\"";
        if (params.format > 0) args += " --netplay-format=" + std::to_string(params.format);
        if (!params.mode.empty()) args += " --netplay-mode=" + sanitize_arg(params.mode);
        if (!params.server_host.empty()) args += " --netplay-server=" + sanitize_arg(params.server_host);
        if (params.runahead_frames >= 0) {
            const int max_ra = std::clamp(params.delay_frames, 0, 3);
            args += " --netplay-runahead=" + std::to_string(std::clamp(params.runahead_frames, 0, max_ra));
        }
        if (!params.replay_out_path.empty()) {
            args += " --replay-out=\"" + sanitize_arg(params.replay_out_path) + "\"";
        }
        if (!params.match_detect_args.empty()) {
            args += " " + params.match_detect_args;
        }
    }
    return spawn_process(cfg.executable_path, args, out_error, out_process_handle);
}

std::string EmulatorRegistry::find_rom_for_game(const EmulatorConfig& cfg, const std::string& game_name) const {
    std::string resolved;
    if (has_rom_for_game(cfg, game_name, &resolved)) {
        return resolved;
    }
    return game_name;
}

bool EmulatorRegistry::has_rom_for_game(const EmulatorConfig& cfg, const std::string& game_name, std::string* out_path) const {
    if (game_name.empty()) return false;
    std::error_code ec;
    const fs::path direct(game_name);
    if (fs::is_regular_file(direct, ec)) {
        if (out_path) *out_path = direct.string();
        return true;
    }
    const std::string needle = to_lower_ascii(direct.filename().string());
    const std::string needle_stem = to_lower_ascii(direct.stem().string());
    for (const auto& path : scan_roms(cfg)) {
        const fs::path p(path);
        if (to_lower_ascii(p.filename().string()) == needle ||
            to_lower_ascii(p.stem().string()) == needle_stem) {
            if (out_path) *out_path = path;
            return true;
        }
    }
    return false;
}

std::string EmulatorRegistry::compute_rom_hash(const EmulatorConfig& cfg, const std::string& path_or_name) const {
    std::string resolved;
    if (!has_rom_for_game(cfg, path_or_name, &resolved)) {
        return {};
    }
    std::error_code ec;
    const fs::path p(resolved);
    const uintmax_t fsize = fs::file_size(p, ec);
    if (ec || fsize == 0) {
        return {};
    }
    const auto ftime = fs::last_write_time(p, ec);
    const long long mtime_cnt = ec ? 0LL : static_cast<long long>(ftime.time_since_epoch().count());

    auto cit = m_rom_hash_cache.find(resolved);
    if (cit != m_rom_hash_cache.end() && cit->second.size == fsize && cit->second.mtime == mtime_cnt) {
        return cit->second.hash;
    }

    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return {};
    }

    auto crc32_finish = [](uint32_t crc) -> std::string {
        crc ^= 0xFFFFFFFFu;
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%08x", crc);
        return std::string(buf);
    };
    auto crc32_update = [](uint32_t crc, const unsigned char* data, size_t len) -> uint32_t {
        for (size_t i = 0; i < len; ++i) {
            crc ^= data[i];
            for (int b = 0; b < 8; ++b) {
                crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
            }
        }
        return crc;
    };

    const std::string ext = to_lower_ascii(p.extension().string());
    std::string result;

    if (ext == ".zip") {
        // Read first local file header (PK\x03\x04) to extract stored uncompressed CRC-32 if present.
        unsigned char lfh[30] = {};
        ifs.read(reinterpret_cast<char*>(lfh), sizeof(lfh));
        if (ifs.gcount() == 30 && lfh[0] == 'P' && lfh[1] == 'K' && lfh[2] == 3 && lfh[3] == 4) {
            const uint16_t flags = static_cast<uint16_t>(lfh[6] | (lfh[7] << 8));
            const uint32_t crc = static_cast<uint32_t>(lfh[14]) |
                                 (static_cast<uint32_t>(lfh[15]) << 8) |
                                 (static_cast<uint32_t>(lfh[16]) << 16) |
                                 (static_cast<uint32_t>(lfh[17]) << 24);
            if ((flags & 0x0008u) == 0 && crc != 0) {
                char buf[16];
                std::snprintf(buf, sizeof(buf), "%08x", crc);
                result = buf;
            }
        }
    }

    if (result.empty()) {
        ifs.clear();
        ifs.seekg(0, std::ios::beg);
        if ((ext == ".sfc" || ext == ".smc") && fsize >= 32768 && (fsize % 1024 == 512)) {
            ifs.seekg(512, std::ios::beg);
        }
        uint32_t crc = 0xFFFFFFFFu;
        unsigned char buf[65536];
        while (ifs.good()) {
            ifs.read(reinterpret_cast<char*>(buf), sizeof(buf));
            const std::streamsize got = ifs.gcount();
            if (got <= 0) break;
            crc = crc32_update(crc, buf, static_cast<size_t>(got));
        }
        result = crc32_finish(crc);
    }

    m_rom_hash_cache[resolved] = CachedRomHash{fsize, mtime_cnt, result};
    return result;
}

bool EmulatorRegistry::is_rom_compatible(
    const EmulatorConfig& cfg,
    const std::string& path_or_name,
    std::string* out_reason,
    const std::string& expected_hash
) const {
    if (path_or_name.empty()) {
        if (out_reason) *out_reason = "No ROM selected.";
        return false;
    }
    std::string resolved;
    if (!has_rom_for_game(cfg, path_or_name, &resolved)) {
        if (out_reason) *out_reason = "ROM not found in your ROMs folder.";
        return false;
    }
    std::error_code ec;
    const fs::path p(resolved);
    const uintmax_t fsize = fs::file_size(p, ec);
    if (ec || fsize == 0) {
        if (out_reason) *out_reason = "ROM file is empty or unreadable.";
        return false;
    }

    const std::string ext = to_lower_ascii(p.extension().string());
    const auto exts = split_extensions(cfg.rom_extensions);
    if (!exts.empty() && std::find(exts.begin(), exts.end(), ext) == exts.end()) {
        if (out_reason) *out_reason = "Incompatible ROM format (" + (ext.empty() ? "no extension" : ext) + ").";
        return false;
    }

    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        if (out_reason) *out_reason = "Cannot open ROM file.";
        return false;
    }

    if (ext == ".zip") {
        unsigned char hdr[2] = {};
        ifs.read(reinterpret_cast<char*>(hdr), 2);
        if (ifs.gcount() < 2 || hdr[0] != 'P' || hdr[1] != 'K') {
            if (out_reason) *out_reason = "Incompatible or corrupt ZIP archive.";
            return false;
        }
    } else if (ext == ".7z") {
        unsigned char hdr[6] = {};
        ifs.read(reinterpret_cast<char*>(hdr), 6);
        static constexpr unsigned char k7z[6] = {0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C};
        if (ifs.gcount() < 6 || std::memcmp(hdr, k7z, 6) != 0) {
            if (out_reason) *out_reason = "Incompatible or corrupt 7z archive.";
            return false;
        }
    } else if (ext == ".sfc" || ext == ".smc") {
        if (fsize < 32768 || (fsize % 1024 != 0 && fsize % 1024 != 512)) {
            if (out_reason) *out_reason = "Incompatible SNES ROM size (corrupt or truncated).";
            return false;
        }
    }

    if (!expected_hash.empty()) {
        const std::string local_hash = compute_rom_hash(cfg, resolved);
        if (!local_hash.empty() && local_hash != expected_hash) {
            if (out_reason) *out_reason = "Incompatible ROM (different checksum/version).";
            return false;
        }
    }

    if (out_reason) out_reason->clear();
    return true;
}

bool EmulatorRegistry::poll_process_exited(void*& process_handle) {
#ifdef _WIN32
    if (!process_handle) return false;
    HANDLE h = static_cast<HANDLE>(process_handle);
    if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {
        CloseHandle(h);
        process_handle = nullptr;
        return true;
    }
    return false;
#else
    (void)process_handle;
    return false;
#endif
}

std::string EmulatorRegistry::expand_args(const std::string& tmpl, const NetplayLaunchParams& params) const {
    std::string out = tmpl;
    replace_all(out, "{rom}", params.rom_path);
    replace_all(out, "{remote_ip}", params.remote_ip);
    replace_all(out, "{local_port}", std::to_string(params.local_port));
    replace_all(out, "{remote_port}", std::to_string(params.remote_port));
    replace_all(out, "{delay}", std::to_string(params.delay_frames));
    return out;
}

bool EmulatorRegistry::spawn_process(
    const std::string& exe_path,
    const std::string& args,
    std::string& out_error,
    void** out_process_handle
) const {
    if (exe_path.empty()) {
        out_error = "Emulator executable path is not configured. Set it in Settings -> Emulators.";
        return false;
    }

    std::error_code ec;
    if (!fs::exists(exe_path, ec)) {
        out_error = "Executable not found: " + exe_path;
        return false;
    }

#ifdef _WIN32
    std::string cmd = "\"" + exe_path + "\"";
    if (!args.empty()) {
        cmd += " " + args;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    const fs::path work_dir = fs::path(utf8_to_wide_emu(exe_path)).parent_path();
    const std::wstring wwork_dir = work_dir.wstring();
    const wchar_t* cwd = wwork_dir.empty() ? nullptr : wwork_dir.c_str();

    std::wstring wcmd = utf8_to_wide_emu(cmd);
    if (wcmd.empty()) {
        // Fallback if path came from ANSI/ACP instead of UTF-8
        wcmd.assign(cmd.begin(), cmd.end());
    }
    std::vector<wchar_t> cmd_buf(wcmd.begin(), wcmd.end());
    cmd_buf.push_back(L'\0');

    if (!CreateProcessW(
            nullptr,
            cmd_buf.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            cwd,
            &si,
            &pi)) {
        out_error = "CreateProcessW failed (error " + std::to_string(GetLastError()) + ")";
        return false;
    }

    if (out_process_handle) {
        *out_process_handle = static_cast<void*>(pi.hProcess);
    } else {
        CloseHandle(pi.hProcess);
    }
    CloseHandle(pi.hThread);
    return true;
#else
    out_error = "Process launching is currently only implemented for Windows.";
    return false;
#endif
}

} // namespace client::core
