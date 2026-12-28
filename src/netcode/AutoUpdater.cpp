#include "netcode/AutoUpdater.hpp"
#include "core/AppVersion.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <urlmon.h>
#endif

namespace client::netcode {

namespace {

std::string to_lower_hex(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::vector<int> parse_semver(const std::string& v) {
    std::vector<int> parts;
    int cur = 0;
    bool has_digit = false;
    for (char ch : v) {
        if (ch >= '0' && ch <= '9') {
            cur = cur * 10 + (ch - '0');
            has_digit = true;
        } else if (ch == '.') {
            parts.push_back(has_digit ? cur : 0);
            cur = 0;
            has_digit = false;
        }
    }
    if (has_digit) parts.push_back(cur);
    while (parts.size() < 3) parts.push_back(0);
    return parts;
}

} // namespace

AutoUpdater::~AutoUpdater() {
    m_abort.store(true);
    if (m_thread.joinable()) {
        m_thread.join();
    }
    if (m_verify_thread.joinable()) {
        m_verify_thread.join();
    }
}

std::string AutoUpdater::compute_file_sha256(const std::string& file_path) {
    if (file_path.empty()) return {};
    std::ifstream f(file_path, std::ios::binary);
    if (!f.is_open()) return {};

    static constexpr uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    auto rotr = [](uint32_t x, uint32_t n) -> uint32_t { return (x >> n) | (x << (32 - n)); };
    auto transform = [&](const uint8_t block[64]) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16)
                 | (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], g = h[5], f0 = h[6], h0 = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & g) ^ ((~e) & f0);
            const uint32_t temp1 = h0 + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;
            h0 = f0; f0 = g; g = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += g; h[6] += f0; h[7] += h0;
    };

    uint8_t blk[64] = {};
    size_t blk_len = 0;
    uint64_t total_bytes = 0;
    char buf[65536];
    while (f.read(buf, sizeof(buf)) || f.gcount() > 0) {
        const std::streamsize n = f.gcount();
        total_bytes += static_cast<uint64_t>(n);
        for (std::streamsize i = 0; i < n; ++i) {
            blk[blk_len++] = static_cast<uint8_t>(buf[i]);
            if (blk_len == 64) {
                transform(blk);
                blk_len = 0;
            }
        }
    }
    blk[blk_len++] = 0x80u;
    if (blk_len > 56) {
        while (blk_len < 64) blk[blk_len++] = 0;
        transform(blk);
        blk_len = 0;
    }
    while (blk_len < 56) blk[blk_len++] = 0;
    const uint64_t bit_len = total_bytes * 8ULL;
    for (int i = 0; i < 8; ++i) {
        blk[56 + i] = static_cast<uint8_t>((bit_len >> ((7 - i) * 8)) & 0xffu);
    }
    transform(blk);

    static constexpr char HEX[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (int i = 0; i < 8; ++i) {
        for (int s = 28; s >= 0; s -= 4) {
            out.push_back(HEX[(h[i] >> s) & 0xfu]);
        }
    }
    return out;
}

std::string AutoUpdater::compute_self_exe_sha256() {
#ifdef _WIN32
    char exe_path[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return {};
    return compute_file_sha256(std::string(exe_path, len));
#else
    return {};
#endif
}

bool AutoUpdater::is_newer_version(const std::string& remote_ver, const std::string& local_ver) {
    if (remote_ver.empty()) return false;
    const auto r = parse_semver(remote_ver);
    const auto l = parse_semver(local_ver);
    for (size_t i = 0; i < 3; ++i) {
        if (r[i] != l[i]) return r[i] > l[i];
    }
    return false;
}

bool AutoUpdater::http_get_raw(const std::string& host, int port, const std::string& path, std::string& out_body, int timeout_ms) {
#ifdef _WIN32
    out_body.clear();
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return false;
    }

    SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s == INVALID_SOCKET) {
        freeaddrinfo(res);
        return false;
    }

    DWORD tv = static_cast<DWORD>(timeout_ms);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));

    if (connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen)) != 0) {
        freeaddrinfo(res);
        closesocket(s);
        return false;
    }
    freeaddrinfo(res);

    const std::string req =
        "GET " + path + " HTTP/1.1\r\n"
        "Host: " + host + "\r\n"
        "Connection: close\r\n\r\n";

    size_t sent = 0;
    while (sent < req.size()) {
        const int n = send(s, req.data() + sent, static_cast<int>(req.size() - sent), 0);
        if (n <= 0) {
            closesocket(s);
            return false;
        }
        sent += static_cast<size_t>(n);
    }

    std::string raw;
    char buf[8192];
    for (;;) {
        const int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<size_t>(n));
    }
    closesocket(s);

    const size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) return false;
    if (raw.rfind("HTTP/1.1 200", 0) != 0 && raw.rfind("HTTP/1.0 200", 0) != 0) {
        return false;
    }
    out_body = raw.substr(hdr_end + 4);
    return true;
#else
    (void)host; (void)port; (void)path; (void)out_body; (void)timeout_ms;
    return false;
#endif
}

bool AutoUpdater::apply_version_json(const std::string& json_str) {
    if (m_skip_update.load()) return false;
    try {
        std::string clean_json = json_str;
        if (clean_json.size() >= 3 &&
            static_cast<unsigned char>(clean_json[0]) == 0xEF &&
            static_cast<unsigned char>(clean_json[1]) == 0xBB &&
            static_cast<unsigned char>(clean_json[2]) == 0xBF) {
            clean_json.erase(0, 3);
        }
        const auto j = nlohmann::json::parse(clean_json);
        const std::string ver = j.value("version", "");
        const std::string url = j.value("url", "/api/update/download");
        const std::string pkg_type = j.value("package_type", "installer");
        const std::string remote_sha = to_lower_hex(j.value("exe_sha256", ""));
        const std::string remote_inst_sha = to_lower_hex(j.value("installer_sha256", ""));
        const uint64_t sz = j.value("size", uint64_t(0));
        const std::string local_sha = compute_self_exe_sha256();

        bool needs_update = is_newer_version(ver, ROLLBACK_CLIENT_APP_VERSION);
        if (!needs_update && !ver.empty() && ver == ROLLBACK_CLIENT_APP_VERSION && remote_sha.size() == 64) {
            if (!local_sha.empty() && local_sha != remote_sha) {
                needs_update = true;
            }
        }

        std::lock_guard<std::mutex> lk(m_mutex);
        m_local_sha256 = local_sha;
        m_remote_sha256 = remote_sha;
        m_remote_installer_sha256 = remote_inst_sha;
        m_remote_version = ver;
        m_update_url = url.empty() ? "/api/update/download" : url;
        m_pkg_type = pkg_type.empty() ? "installer" : pkg_type;
        m_expected_size = sz;
        m_error.clear();
        return !ver.empty() && sz > 0 && needs_update;
    } catch (...) {
        return false;
    }
}

static bool has_no_autoupdate_marker() {
#ifdef _WIN32
    char exe_buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameA(nullptr, exe_buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        const auto marker = std::filesystem::path(exe_buf).parent_path() / "no_autoupdate.txt";
        return std::filesystem::exists(marker);
    }
#endif
    return std::filesystem::exists("no_autoupdate.txt");
}

void AutoUpdater::start_check(const std::string& server_host) {
    if (has_no_autoupdate_marker()) {
        m_skip_update.store(true);
        m_state.store(static_cast<int>(UpdateState::UpToDate));
        return;
    }
    if (m_state.load() == static_cast<int>(UpdateState::Checking) ||
        m_state.load() == static_cast<int>(UpdateState::Downloading)) {
        return;
    }
    if (m_thread.joinable()) m_thread.join();
    m_abort.store(false);
    m_state.store(static_cast<int>(UpdateState::Checking));

    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_local_sha256 = compute_self_exe_sha256();
        m_error.clear();
    }

    m_thread = std::thread([this, server_host]() {
        std::string body;
        if (http_get_raw(server_host, 7078, "/api/version", body, 4000) && !m_abort.load()) {
            if (apply_version_json(body)) {
                m_state.store(static_cast<int>(UpdateState::Available));
                return;
            }
            if (!m_abort.load()) {
                m_state.store(static_cast<int>(UpdateState::UpToDate));
            }
            return;
        }
        if (!m_abort.load()) {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_error = "Update server unreachable or no update manifest configured.";
            m_state.store(static_cast<int>(UpdateState::Error));
        }
    });
}

bool AutoUpdater::verify_latest_build(const std::string& server_host) {
    if (has_no_autoupdate_marker() || m_skip_update.load()) return true;
    std::string body;
    if (http_get_raw(server_host, 7078, "/api/version", body, 2500)) {
        if (apply_version_json(body)) {
            m_state.store(static_cast<int>(UpdateState::Available));
            return false;
        }
    }
    return true;
}

bool AutoUpdater::verify_latest_build_async(const std::string& server_host) {
    if (has_no_autoupdate_marker() || m_skip_update.load()) return true;
    const auto st = static_cast<UpdateState>(m_state.load());
    if (st == UpdateState::Available || st == UpdateState::Downloading || st == UpdateState::ReadyToRestart) {
        return false;
    }

    const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const int64_t last_ms = m_last_async_verify_ms.load();
    if (last_ms != 0 && (now_ms - last_ms) < 60000) {
        return true;
    }
    if (m_async_verify_busy.exchange(true)) {
        return true;
    }
    m_last_async_verify_ms.store(now_ms);
    if (m_verify_thread.joinable()) {
        m_verify_thread.join();
    }
    m_verify_thread = std::thread([this, server_host]() {
        std::string body;
        if (!m_abort.load() && http_get_raw(server_host, 7078, "/api/version", body, 2500) && !m_abort.load()) {
            if (apply_version_json(body)) {
                int expected = static_cast<int>(UpdateState::UpToDate);
                if (!m_state.compare_exchange_strong(expected, static_cast<int>(UpdateState::Available))) {
                    expected = static_cast<int>(UpdateState::Idle);
                    m_state.compare_exchange_strong(expected, static_cast<int>(UpdateState::Available));
                }
            }
        }
        m_async_verify_busy.store(false);
    });
    return true;
}

void AutoUpdater::start_download(const std::string& server_host) {
    if (m_state.load() == static_cast<int>(UpdateState::Downloading)) return;
    if (m_thread.joinable()) m_thread.join();
    m_abort.store(false);
    m_state.store(static_cast<int>(UpdateState::Downloading));

    std::string url;
    std::string pkg_type;
    std::string expected_installer_sha;
    uint64_t expected_size = 0;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        url = m_update_url.empty() ? "/api/update/download" : m_update_url;
        pkg_type = m_pkg_type.empty() ? "installer" : m_pkg_type;
        expected_installer_sha = m_remote_installer_sha256;
        expected_size = m_expected_size;
        m_error.clear();
    }

    m_thread = std::thread([this, server_host, url, pkg_type, expected_installer_sha, expected_size]() {
#ifdef _WIN32
        char exe_path[MAX_PATH] = {};
        const DWORD len = GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_error = "Failed to locate current executable.";
            m_state.store(static_cast<int>(UpdateState::Error));
            return;
        }
        const std::string exe_str(exe_path, len);

        char temp_dir[MAX_PATH] = {};
        const DWORD tlen = GetTempPathA(MAX_PATH, temp_dir);
        const std::string setup_path = (tlen > 0 && tlen < MAX_PATH)
            ? (std::string(temp_dir, tlen) + "RollbackClientSetup.exe")
            : (exe_str + ".setup.exe");
        const std::string new_path = exe_str + ".new";
        const std::string target_path = (pkg_type == "installer") ? setup_path : new_path;

        const bool is_full_url = (url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0);
        if (is_full_url) {
            DeleteFileA(target_path.c_str());
            const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            HMODULE hUrlmon = LoadLibraryA("urlmon.dll");
            using PFN_URLDownloadToFileA = HRESULT(WINAPI*)(void*, LPCSTR, LPCSTR, DWORD, void*);
            auto pDownload = hUrlmon ? reinterpret_cast<PFN_URLDownloadToFileA>(reinterpret_cast<void*>(GetProcAddress(hUrlmon, "URLDownloadToFileA"))) : nullptr;
            const HRESULT hr = pDownload ? pDownload(nullptr, url.c_str(), target_path.c_str(), 0, nullptr) : E_FAIL;
            if (hUrlmon) FreeLibrary(hUrlmon);
            if (SUCCEEDED(com_hr)) CoUninitialize();
            if (m_abort.load()) return;
            if (FAILED(hr)) {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "HTTPS download failed.";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }
            std::ifstream check_in(target_path, std::ios::binary);
            char magic[2] = {};
            std::error_code fsec;
            const auto fsz = std::filesystem::file_size(target_path, fsec);
            check_in.read(magic, 2);
            if (fsec || fsz < 1024 || check_in.gcount() < 2 || magic[0] != 'M' || magic[1] != 'Z' ||
                (expected_size > 1 && static_cast<uint64_t>(fsz) != expected_size)) {
                DeleteFileA(target_path.c_str());
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "Invalid update package downloaded.";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }
        } else {
            std::string bin;
            if (!http_get_raw(server_host, 7078, url, bin, 120000)) {
                if (!m_abort.load()) {
                    std::lock_guard<std::mutex> lk(m_mutex);
                    m_error = "Download failed (server unreachable or timeout).";
                    m_state.store(static_cast<int>(UpdateState::Error));
                }
                return;
            }
            if (m_abort.load()) return;

            if (bin.size() < 1024 || bin[0] != 'M' || bin[1] != 'Z' || (expected_size > 1 && bin.size() != expected_size)) {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "Invalid update package received.";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }

            std::ofstream out(target_path, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "Cannot write update file.";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }
            out.write(bin.data(), static_cast<std::streamsize>(bin.size()));
            out.flush();
            if (out.fail()) {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "Failed writing update file to disk.";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }
        }

        if (expected_installer_sha.size() == 64) {
            const std::string actual_sha = compute_file_sha256(target_path);
            if (actual_sha.empty() || actual_sha != expected_installer_sha) {
                DeleteFileA(target_path.c_str());
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "Update package integrity check failed (SHA-256 mismatch).";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }
        }

        if (pkg_type == "installer") {
            std::string install_dir = exe_str;
            const size_t slash = install_dir.find_last_of("\\/");
            if (slash != std::string::npos) install_dir = install_dir.substr(0, slash);
            while (install_dir.size() > 1 && (install_dir.back() == '\\' || install_dir.back() == '/')) {
                install_dir.pop_back();
            }
            const std::string cmd = "\"" + setup_path + "\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /DIR=\"" + install_dir + "\"";
            std::vector<char> cmd_buf(cmd.begin(), cmd.end());
            cmd_buf.push_back('\0');
            STARTUPINFOA si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (!CreateProcessA(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "Failed to launch installer.";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            m_state.store(static_cast<int>(UpdateState::ReadyToRestart));
            return;
        }

        const std::string bat_path = exe_str + ".update.bat";
        {
            std::ofstream bat(bat_path, std::ios::trunc);
            if (!bat.is_open()) {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_error = "Failed to create updater script.";
                m_state.store(static_cast<int>(UpdateState::Error));
                return;
            }
            bat << "@echo off\r\n"
                << "timeout /t 1 /nobreak >nul\r\n"
                << ":loop\r\n"
                << "move /Y \"" << new_path << "\" \"" << exe_str << "\" >nul 2>&1\r\n"
                << "if errorlevel 1 (\r\n"
                << "    timeout /t 1 /nobreak >nul\r\n"
                << "    goto loop\r\n"
                << ")\r\n"
                << "start \"\" /B \"" << exe_str << "\"\r\n"
                << "del \"%~f0\"\r\n";
        }

        const std::string cmd = "cmd.exe /c \"" + bat_path + "\"";
        std::vector<char> cmd_buf(cmd.begin(), cmd.end());
        cmd_buf.push_back('\0');
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessA(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_error = "Failed to launch updater helper.";
            m_state.store(static_cast<int>(UpdateState::Error));
            return;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        m_state.store(static_cast<int>(UpdateState::ReadyToRestart));
#else
        (void)server_host; (void)url; (void)pkg_type; (void)expected_size;
#endif
    });
}

std::string AutoUpdater::remote_version() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_remote_version;
}

std::string AutoUpdater::local_sha256() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_local_sha256;
}

std::string AutoUpdater::remote_sha256() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_remote_sha256;
}

std::string AutoUpdater::error_message() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_error;
}

uint64_t AutoUpdater::expected_size() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_expected_size;
}

} // namespace client::netcode
