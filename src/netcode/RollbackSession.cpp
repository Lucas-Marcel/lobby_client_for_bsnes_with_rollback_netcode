#include "netcode/RollbackSession.hpp"

#include <iostream>

namespace client {

RollbackSession::~RollbackSession() {
    stop();
}

bool RollbackSession::start(const RollbackConfig& config) {
    stop();
    m_config = config;
    m_current_frame = 0;
    m_rollback_count = 0;
    m_state_ring.resize(m_config.max_rollback_frames + 1);
    m_active = true;

    std::cout << "[RollbackSession] Started (delay=" << m_config.input_delay_frames
              << ", max_rollback=" << m_config.max_rollback_frames << ")\n";
    return true;
}

void RollbackSession::stop() {
    if (!m_active) {
        return;
    }
    m_active = false;
    m_state_ring.clear();
}

void RollbackSession::advance_frame(CoreHost& core, uint32_t local_input) {
    if (!m_active || !core.is_loaded()) {
        return;
    }

    // Save current state into ring buffer before stepping.
    if (!m_state_ring.empty()) {
        const size_t slot = m_current_frame % m_state_ring.size();
        core.save_state(m_state_ring[slot]);
    }

    // Step core with local input and predicted/placeholder remote input (0).
    core.step_frame(local_input, 0);
    ++m_current_frame;
}

} // namespace client
