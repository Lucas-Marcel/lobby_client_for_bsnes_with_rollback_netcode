#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace client::netcode {

enum class RomPackState {
    Idle,
    Checking,
    Downloading,
    Extracting,
    UpToDate,
    Synced,
    Error
};

/// Background Archive.org / HTTP ROM pack synchronizer.
/// Configured via a local `rompack_url.txt` (never hardcoded in source).
class RomPackSync {
public:
    RomPackSync() = default;
    ~RomPackSync();

    RomPackSync(const RomPackSync&) = delete;
    RomPackSync& operator=(const RomPackSync&) = delete;

    /// Returns true if a valid rompack URL/item is configured on disk.
    bool is_configured() const;

    /// Starts an asynchronous check (and downloads/extracts if missing ROMs or remote CRC-32 changed).
    void start_sync(const std::string& roms_dir, bool force = false);

    RomPackState state() const { return m_state.load(); }
    int downloaded_count() const { return m_downloaded_count.load(); }
    std::string status_message() const;

    /// Returns true once when a sync just finished (with success or error) so the UI can rescan & notify.
    bool consume_finished(bool& out_success, std::string& out_message);

private:
    static std::vector<std::string> load_configured_sources();
    static std::string extract_archive_org_id(const std::string& url_or_id);
    static std::string state_file_path();

    std::atomic<RomPackState> m_state{RomPackState::Idle};
    std::atomic<int> m_downloaded_count{0};
    std::atomic<bool> m_abort{false};
    std::atomic<bool> m_just_finished{false};
    std::atomic<bool> m_last_success{false};

    mutable std::mutex m_mtx;
    std::string m_status_msg;
    std::thread m_thread;
};

} // namespace client::netcode
