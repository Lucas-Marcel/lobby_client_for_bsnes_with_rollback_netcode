#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace client::netcode {

enum class UpdateState {
    Idle = 0,
    Checking = 1,
    Available = 2,
    Downloading = 3,
    Error = 4,
    ReadyToRestart = 5,
    UpToDate = 6
};

class AutoUpdater {
public:
    AutoUpdater() = default;
    ~AutoUpdater();

    AutoUpdater(const AutoUpdater&) = delete;
    AutoUpdater& operator=(const AutoUpdater&) = delete;

    static std::string compute_self_exe_sha256();
    static bool is_newer_version(const std::string& remote_ver, const std::string& local_ver);

    void start_check(const std::string& server_host);
    void start_download(const std::string& server_host);
    bool verify_latest_build(const std::string& server_host);
    void skip_update() { m_skip_update.store(true); }

    UpdateState state() const { return static_cast<UpdateState>(m_state.load()); }
    bool is_skipped() const { return m_skip_update.load(); }

    std::string remote_version() const;
    std::string local_sha256() const;
    std::string remote_sha256() const;
    std::string error_message() const;
    uint64_t expected_size() const;

private:
    bool apply_version_json(const std::string& json_str);
    static bool http_get_raw(const std::string& host, int port, const std::string& path, std::string& out_body, int timeout_ms);

    std::atomic<int> m_state{static_cast<int>(UpdateState::Idle)};
    std::atomic<bool> m_abort{false};
    std::atomic<bool> m_skip_update{false};

    mutable std::mutex m_mutex;
    std::string m_remote_version;
    std::string m_update_url;
    std::string m_pkg_type;
    std::string m_remote_sha256;
    std::string m_local_sha256;
    std::string m_error;
    uint64_t m_expected_size = 0;

    std::thread m_thread;
};

} // namespace client::netcode
