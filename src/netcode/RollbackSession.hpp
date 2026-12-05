#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/CoreHost.hpp"

namespace client {

/// Configuration parameters for a rollback netcode session.
struct RollbackConfig {
    uint16_t local_port = 7000;
    std::string remote_host = "127.0.0.1";
    uint16_t remote_port = 7001;
    uint32_t input_delay_frames = 2;
    uint32_t max_rollback_frames = 8;
};

/// Manages input delay, frame prediction, savestate ring-buffering, and UDP
/// synchronization for deterministic rollback netcode.
class RollbackSession {
public:
    RollbackSession() = default;
    ~RollbackSession();

    RollbackSession(const RollbackSession&) = delete;
    RollbackSession& operator=(const RollbackSession&) = delete;

    /// Initializes the rollback session and prepares the state ring buffer.
    bool start(const RollbackConfig& config);

    /// Stops the session and closes any network sockets.
    void stop();

    /// Submits local player input for the current frame and advances netcode state.
    void advance_frame(CoreHost& core, uint32_t local_input);

    bool is_active() const { return m_active; }
    uint32_t current_frame() const { return m_current_frame; }
    uint32_t rollback_count() const { return m_rollback_count; }

private:
    bool m_active = false;
    RollbackConfig m_config;
    uint32_t m_current_frame = 0;
    uint32_t m_rollback_count = 0;
    std::vector<SaveState> m_state_ring;
};

} // namespace client
