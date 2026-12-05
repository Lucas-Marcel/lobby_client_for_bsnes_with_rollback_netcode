#include "core/CoreHost.hpp"

#include <iostream>

namespace client {

CoreHost::~CoreHost() {
    unload();
}

bool CoreHost::load_core(const std::string& core_path, const std::string& content_path) {
    unload();
    m_core_path = core_path;
    m_content_path = content_path;
    m_frame = 0;
    m_loaded = true;

    std::cout << "[CoreHost] Loaded core placeholder: " << m_core_path << '\n';
    return true;
}

void CoreHost::unload() {
    if (!m_loaded) {
        return;
    }
    m_loaded = false;
    m_frame = 0;
    m_core_path.clear();
    m_content_path.clear();
}

void CoreHost::step_frame(uint32_t /*p1_input*/, uint32_t /*p2_input*/) {
    if (!m_loaded) {
        return;
    }
    ++m_frame;
}

bool CoreHost::save_state(SaveState& out_state) const {
    if (!m_loaded) {
        return false;
    }
    out_state.frame = m_frame;
    // Placeholder deterministic payload until a concrete core (e.g., Libretro) is wired.
    out_state.data.assign(sizeof(m_frame), 0);
    return true;
}

bool CoreHost::load_state(const SaveState& state) {
    if (!m_loaded) {
        return false;
    }
    m_frame = state.frame;
    return true;
}

} // namespace client
