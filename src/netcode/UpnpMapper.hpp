#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace client::netcode {

/// Zero-dependency asynchronous UPnP IGD port mapper (Windows Winsock).
/// Discovers the local router via SSDP multicast and requests a UDP port mapping
/// to improve direct P2P connectivity when not behind carrier-grade NAT.
class UpnpMapper {
public:
    UpnpMapper() = default;
    ~UpnpMapper();

    UpnpMapper(const UpnpMapper&) = delete;
    UpnpMapper& operator=(const UpnpMapper&) = delete;

    /// Starts background SSDP discovery + SOAP AddPortMapping for UDP `port`.
    void start_mapping(uint16_t port, const std::string& description = "Super Bbattle");

    bool is_mapped() const { return m_mapped.load(); }

private:
    void worker_main(uint16_t port, std::string description);
    void unmap_if_needed();

    std::atomic<bool> m_abort{false};
    std::atomic<bool> m_mapped{false};
    std::mutex m_mtx;
    std::string m_ctrl_host;
    int m_ctrl_port = 80;
    std::string m_ctrl_path;
    std::string m_service_type;
    uint16_t m_mapped_port = 0;
    std::thread m_thread;
};

} // namespace client::netcode
