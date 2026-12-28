#include "netcode/RomPackSync.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace client::netcode {

namespace fs = std::filesystem;

namespace {

std::string trim_copy(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string url_encode_path_segment(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

bool dir_has_roms(const std::string& roms_dir) {
    if (roms_dir.empty()) return false;
    std::error_code ec;
    if (!fs::exists(roms_dir, ec)) return false;
    for (const auto& entry : fs::directory_iterator(roms_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = to_lower_ascii(entry.path().extension().string());
        if (ext == ".sfc" || ext == ".smc" || ext == ".zip" || ext == ".7z") {
            return true;
        }
    }
    return false;
}

#ifdef _WIN32
bool https_get_string(const std::wstring& host, const std::wstring& path, std::string& out_body, int timeout_ms) {
    out_body.clear();
    HINTERNET hSession = WinHttpOpen(
        L"SuperBbattleRomSync/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"GET",
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE
    );
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD status = 0;
        DWORD sz = sizeof(status);
        WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status,
            &sz,
            WINHTTP_NO_HEADER_INDEX
        );
        if (status == 200) {
            bool read_ok = true;
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                std::string chunk(avail, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(hRequest, chunk.data(), avail, &read)) { read_ok = false; break; }
                if (read == 0) break;
                chunk.resize(read);
                out_body += chunk;
            }
            ok = read_ok && !out_body.empty();
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool download_file_winhttp_once(const std::string& url, const std::string& dst_path, const std::atomic<bool>* abort_flag) {
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
    if (wlen <= 1) return false;
    std::wstring wurl(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wurl.data(), wlen);

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        return false;
    }

    HINTERNET hSession = WinHttpOpen(
        L"SuperBbattleRomSync/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 15000, 15000, 30000, 60000);
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"GET",
        path,
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        flags
    );
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD status = 0;
        DWORD sz = sizeof(status);
        WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &status,
            &sz,
            WINHTTP_NO_HEADER_INDEX
        );

        wchar_t ctype[256] = {};
        DWORD ctype_sz = sizeof(ctype);
        WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_CONTENT_TYPE,
            WINHTTP_HEADER_NAME_BY_INDEX,
            ctype,
            &ctype_sz,
            WINHTTP_NO_HEADER_INDEX
        );
        std::wstring wct(ctype);
        for (wchar_t& wc : wct) wc = static_cast<wchar_t>(towlower(wc));
        const bool is_html = (wct.find(L"text/html") != std::wstring::npos);

        if (status == 200 && !is_html) {
            std::ofstream ofs(dst_path, std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                char buf[65536];
                DWORD avail = 0;
                ok = true;
                while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                    if (abort_flag && abort_flag->load()) { ok = false; break; }
                    DWORD to_read = (avail > sizeof(buf)) ? static_cast<DWORD>(sizeof(buf)) : avail;
                    DWORD read = 0;
                    if (!WinHttpReadData(hRequest, buf, to_read, &read)) { ok = false; break; }
                    if (read == 0) break;
                    ofs.write(buf, static_cast<std::streamsize>(read));
                    if (!ofs.good()) { ok = false; break; }
                }
                ofs.close();
            }
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    std::error_code ec;
    return ok && fs::exists(dst_path, ec) && fs::file_size(dst_path, ec) > 0;
}

bool download_file_winhttp(const std::string& url, const std::string& dst_path, const std::atomic<bool>* abort_flag = nullptr) {
    std::error_code ec;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (abort_flag && abort_flag->load()) return false;
        if (attempt > 0) {
            Sleep(attempt == 1 ? 800 : 1600);
            if (abort_flag && abort_flag->load()) return false;
        }
        fs::remove(dst_path, ec);
        if (download_file_winhttp_once(url, dst_path, abort_flag)) {
            return true;
        }
    }
    fs::remove(dst_path, ec);
    return false;
}

std::string normalize_google_drive_url(const std::string& url, bool& out_is_gdrive) {
    out_is_gdrive = false;
    if (url.find("drive.google.com") == std::string::npos &&
        url.find("drive.usercontent.google.com") == std::string::npos) {
        return url;
    }
    std::string id;
    if (const size_t p = url.find("/file/d/"); p != std::string::npos) {
        size_t start = p + 8;
        size_t end = url.find_first_of("/?&", start);
        id = url.substr(start, (end == std::string::npos) ? std::string::npos : (end - start));
    } else if (const size_t p2 = url.find("id="); p2 != std::string::npos) {
        size_t start = p2 + 3;
        size_t end = url.find_first_of("&#", start);
        id = url.substr(start, (end == std::string::npos) ? std::string::npos : (end - start));
    }
    if (!id.empty()) {
        out_is_gdrive = true;
        return "https://drive.usercontent.google.com/download?id=" + id + "&export=download&confirm=t";
    }
    return url;
}

bool run_hidden_command(const std::string& cmd_line, const std::atomic<bool>* abort_flag = nullptr) {
    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    std::string mutable_cmd = cmd_line;
    if (!CreateProcessA(
            nullptr,
            mutable_cmd.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        return false;
    }
    DWORD elapsed = 0;
    bool aborted = false;
    while (elapsed < 300000) {
        if (abort_flag && abort_flag->load()) {
            TerminateProcess(pi.hProcess, 1);
            aborted = true;
            break;
        }
        const DWORD wait_rc = WaitForSingleObject(pi.hProcess, 250);
        if (wait_rc == WAIT_OBJECT_0) break;
        elapsed += 250;
    }
    if (elapsed >= 300000 && !aborted) {
        TerminateProcess(pi.hProcess, 1);
    }
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return !aborted && exit_code == 0;
}
#endif

} // namespace

RomPackSync::~RomPackSync() {
    m_abort.store(true);
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void RomPackSync::configure_files(const std::string& config_filename, const std::string& state_filename) {
    if (!config_filename.empty()) m_config_filename = config_filename;
    if (!state_filename.empty()) m_state_filename = state_filename;
}

std::vector<std::string> RomPackSync::load_configured_sources() const {
    auto read_lines = [](const fs::path& p) -> std::vector<std::string> {
        std::vector<std::string> out;
        std::ifstream ifs(p);
        if (!ifs.is_open()) return out;
        std::string line;
        while (std::getline(ifs, line)) {
            line = trim_copy(line);
            if (!line.empty() && line[0] != '#') {
                out.push_back(line);
            }
        }
        return out;
    };
    auto vals = read_lines(m_config_filename);
    if (!vals.empty()) return vals;
#ifdef _WIN32
    char exe_buf[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exe_buf, MAX_PATH) > 0) {
        vals = read_lines(fs::path(exe_buf).parent_path() / m_config_filename);
    }
#endif
    return vals;
}

std::string RomPackSync::state_file_path() const {
#ifdef _WIN32
    char exe_buf[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, exe_buf, MAX_PATH) > 0) {
        return (fs::path(exe_buf).parent_path() / m_state_filename).string();
    }
#endif
    return m_state_filename;
}

std::string RomPackSync::extract_archive_org_id(const std::string& url_or_id) {
    const std::string s = trim_copy(url_or_id);
    if (s.empty()) return {};
    for (const char* marker : {"archive.org/details/", "archive.org/metadata/", "archive.org/download/"}) {
        const size_t pos = s.find(marker);
        if (pos != std::string::npos) {
            std::string rest = s.substr(pos + std::strlen(marker));
            const size_t slash = rest.find('/');
            if (slash != std::string::npos) rest = rest.substr(0, slash);
            const size_t q = rest.find('?');
            if (q != std::string::npos) rest = rest.substr(0, q);
            return trim_copy(rest);
        }
    }
    if (s.find("://") == std::string::npos) {
        return s;
    }
    return {};
}

bool RomPackSync::is_configured() const {
    return !load_configured_sources().empty();
}

std::string RomPackSync::status_message() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_status_msg;
}

bool RomPackSync::consume_finished(bool& out_success, std::string& out_message) {
    if (!m_just_finished.exchange(false)) return false;
    out_success = m_last_success.load();
    std::lock_guard<std::mutex> lk(m_mtx);
    out_message = m_status_msg;
    return true;
}

void RomPackSync::start_sync(const std::string& roms_dir, bool force) {
    const auto cur = m_state.load();
    if (cur == RomPackState::Checking || cur == RomPackState::Downloading || cur == RomPackState::Extracting) {
        return;
    }
    if (m_thread.joinable()) {
        m_thread.join();
    }
    const auto sources = load_configured_sources();
    if (sources.empty() || roms_dir.empty()) {
        return;
    }

    m_abort.store(false);
    m_downloaded_count.store(0);
    m_state.store(RomPackState::Checking);
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_status_msg = "Checking ROM pack...";
    }

    m_thread = std::thread([this, sources, roms_dir, force]() {
#ifdef _WIN32
        auto finish = [&](RomPackState st, bool ok, const std::string& msg, bool notify) {
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_status_msg = msg;
            }
            m_last_success.store(ok);
            m_state.store(st);
            if (notify) m_just_finished.store(true);
        };

        struct RemoteEntry {
            std::string name;
            std::string crc32;
            std::string url;
            bool is_zip = false;
        };

        std::string last_err = "Could not reach ROM pack server.";
        for (size_t src_idx = 0; src_idx < sources.size(); ++src_idx) {
            if (m_abort.load()) return;
            const std::string& src = sources[src_idx];
            const std::string item_id = extract_archive_org_id(src);
            std::vector<RemoteEntry> entries;
            std::string signature;

            if (!item_id.empty()) {
                const std::wstring wpath = L"/metadata/" + std::wstring(item_id.begin(), item_id.end()) + L"/files";
                std::string body;
                bool meta_ok = false;
                for (int attempt = 0; attempt < 3; ++attempt) {
                    if (m_abort.load()) return;
                    if (attempt > 0) Sleep(attempt == 1 ? 800 : 1600);
                    if (https_get_string(L"archive.org", wpath, body, 10000)) {
                        meta_ok = true;
                        break;
                    }
                }
                if (!meta_ok) {
                    last_err = "Could not reach ROM pack server.";
                    continue;
                }
                try {
                    const auto j = nlohmann::json::parse(body);
                    if (j.contains("result") && j["result"].is_array()) {
                        for (const auto& item : j["result"]) {
                            const std::string name = item.value("name", "");
                            if (name.empty()) continue;
                            const std::string ext = to_lower_ascii(fs::path(name).extension().string());
                            if (ext != ".zip" && ext != ".sfc" && ext != ".smc") continue;
                            const std::string crc = item.value("crc32", "");
                            entries.push_back(RemoteEntry{
                                name,
                                crc,
                                "https://archive.org/download/" + item_id + "/" + url_encode_path_segment(name),
                                ext == ".zip"
                            });
                        }
                    }
                } catch (...) {
                    last_err = "Invalid ROM pack metadata.";
                    continue;
                }
                std::sort(entries.begin(), entries.end(), [](const RemoteEntry& a, const RemoteEntry& b) {
                    return a.name < b.name;
                });
                for (const auto& e : entries) {
                    signature += e.name + ":" + e.crc32 + ";";
                }
            } else {
                bool is_gdrive = false;
                const std::string norm_url = normalize_google_drive_url(src, is_gdrive);
                const std::string fname = is_gdrive ? "rompack.zip" : fs::path(src).filename().string();
                const std::string ext = to_lower_ascii(fs::path(fname).extension().string());
                entries.push_back(RemoteEntry{fname.empty() ? "rompack.zip" : fname, "", norm_url, is_gdrive || ext == ".zip" || ext.empty()});
                signature = src;
            }

            if (entries.empty()) {
                last_err = "No ROMs found in remote pack.";
                continue;
            }

            std::string prev_sig;
            {
                std::ifstream sifs(state_file_path());
                if (sifs.is_open()) {
                    std::getline(sifs, prev_sig);
                    prev_sig = trim_copy(prev_sig);
                }
            }
            const bool local_empty = !dir_has_roms(roms_dir);
            if (!force && !local_empty && !signature.empty() && signature == prev_sig) {
                finish(RomPackState::UpToDate, true, "ROM pack is up to date.", false);
                return;
            }

            std::error_code ec;
            fs::create_directories(roms_dir, ec);
            char temp_dir[MAX_PATH] = {};
            const DWORD tlen = GetTempPathA(MAX_PATH, temp_dir);
            const fs::path tmp_root = (tlen > 0) ? fs::path(std::string(temp_dir, tlen)) : fs::temp_directory_path(ec);

            int installed_roms = 0;
            bool source_failed = false;
            for (size_t i = 0; i < entries.size(); ++i) {
                if (m_abort.load()) return;
                const auto& e = entries[i];
                m_state.store(RomPackState::Downloading);
                {
                    std::lock_guard<std::mutex> lk(m_mtx);
                    m_status_msg = "Downloading " + e.name + "...";
                }

                if (!e.is_zip) {
                    const fs::path dst = fs::path(roms_dir) / fs::path(e.name).filename();
                    if (download_file_winhttp(e.url, dst.string(), &m_abort)) {
                        ++installed_roms;
                        m_downloaded_count.store(installed_roms);
                    } else {
                        last_err = "Failed to download " + e.name + ".";
                        source_failed = true;
                        break;
                    }
                    continue;
                }

                const DWORD pid = GetCurrentProcessId();
                const std::string tag = fs::path(m_state_filename).stem().string();
                const fs::path tmp_zip = tmp_root / ("bbattle_" + tag + "_" + std::to_string(pid) + "_" + std::to_string(i) + ".zip");
                const fs::path tmp_ext = tmp_root / ("bbattle_" + tag + "_ext_" + std::to_string(pid) + "_" + std::to_string(i));
                fs::remove(tmp_zip, ec);
                fs::remove_all(tmp_ext, ec);

                if (!download_file_winhttp(e.url, tmp_zip.string(), &m_abort)) {
                    fs::remove(tmp_zip, ec);
                    last_err = "Failed to download " + e.name + ".";
                    source_failed = true;
                    break;
                }

                m_state.store(RomPackState::Extracting);
                {
                    std::lock_guard<std::mutex> lk(m_mtx);
                    m_status_msg = "Extracting " + e.name + "...";
                }
                fs::create_directories(tmp_ext, ec);
                const std::string tar_cmd = "tar.exe -xf \"" + tmp_zip.string() + "\" -C \"" + tmp_ext.string() + "\"";
                bool extracted = run_hidden_command(tar_cmd, &m_abort);
                if (!extracted && !m_abort.load()) {
                    auto escape_ps_sq = [](std::string s) {
                        size_t pos = 0;
                        while ((pos = s.find('\'', pos)) != std::string::npos) {
                            s.replace(pos, 1, "''");
                            pos += 2;
                        }
                        return s;
                    };
                    const std::string ps_cmd =
                        "powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '" +
                        escape_ps_sq(tmp_zip.string()) + "' -DestinationPath '" + escape_ps_sq(tmp_ext.string()) + "' -Force\"";
                    extracted = run_hidden_command(ps_cmd, &m_abort);
                }
                if (!extracted) {
                    fs::remove(tmp_zip, ec);
                    fs::remove_all(tmp_ext, ec);
                    last_err = "Failed to extract " + e.name + ".";
                    source_failed = true;
                    break;
                }

                for (const auto& f : fs::recursive_directory_iterator(tmp_ext, ec)) {
                    if (!f.is_regular_file(ec)) continue;
                    const std::string ext = to_lower_ascii(f.path().extension().string());
                    if (ext == ".sfc" || ext == ".smc" || ext == ".zip" || ext == ".7z") {
                        const fs::path dst = fs::path(roms_dir) / f.path().filename();
                        fs::copy_file(f.path(), dst, fs::copy_options::overwrite_existing, ec);
                        if (!ec) {
                            ++installed_roms;
                            m_downloaded_count.store(installed_roms);
                        }
                    }
                }

                fs::remove(tmp_zip, ec);
                fs::remove_all(tmp_ext, ec);
            }

            if (!source_failed && installed_roms > 0) {
                std::ofstream sofs(state_file_path(), std::ios::trunc);
                if (sofs.is_open()) {
                    sofs << signature << '\n';
                }
                finish(RomPackState::Synced, true, "ROM pack synced (" + std::to_string(installed_roms) + " ROMs).", true);
                return;
            }
            if (!source_failed) {
                last_err = "No ROM files were extracted from pack.";
            }
        }

        finish(RomPackState::Error, false, last_err, true);
#else
        (void)roms_dir;
        (void)force;
        m_state.store(RomPackState::Error);
#endif
    });
}

} // namespace client::netcode
