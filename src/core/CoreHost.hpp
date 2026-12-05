#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace client {

/// Represents a snapshot of emulator state for rollback savestate storage.
struct SaveState {
    uint32_t frame = 0;
    std::vector<uint8_t> data;
};

/// Abstraction over an emulator core (e.g., Libretro) supporting deterministic
/// frame stepping and savestate serialization for rollback netcode.
class CoreHost {
public:
    CoreHost() = default;
    ~CoreHost();

    CoreHost(const CoreHost&) = delete;
    CoreHost& operator=(const CoreHost&) = delete;

    /// Loads an emulator core dynamic library and an optional ROM/content path.
    bool load_core(const std::string& core_path, const std::string& content_path = "");

    /// Unloads the currently active core and releases resources.
    void unload();

    /// Advances the emulation by a single deterministic frame using packed player inputs.
    void step_frame(uint32_t p1_input, uint32_t p2_input);

    /// Serializes the current emulator state into `out_state`.
    bool save_state(SaveState& out_state) const;

    /// Restores emulator state from a previously captured `SaveState`.
    bool load_state(const SaveState& state);

    bool is_loaded() const { return m_loaded; }
    uint32_t current_frame() const { return m_frame; }

private:
    bool m_loaded = false;
    uint32_t m_frame = 0;
    std::string m_core_path;
    std::string m_content_path;
};

} // namespace client
