#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace client::netcode {

/// Lightweight UDP room voice chat powered by SDL2 audio + G.711 u-law (16 kHz mono, 20 ms frames).
/// Completely isolated from rollback netcode UDP traffic (uses server port 7006).
class VoiceChat {
public:
    VoiceChat();
    ~VoiceChat();

    VoiceChat(const VoiceChat&) = delete;
    VoiceChat& operator=(const VoiceChat&) = delete;

    /// Joins a voice room on the relay server. Safe to call while already active (restarts cleanly).
    bool start(
        const std::string& server_host,
        int port,
        const std::string& room_key,
        const std::string& self_name
    );

    /// Leaves the voice room and closes audio devices and socket.
    void stop();

    bool is_active() const { return m_active.load(); }
    bool is_transmitting() const { return m_transmitting.load(); }
    bool is_mic_muted() const { return m_mic_muted.load(); }
    bool is_deafened() const { return m_deafened.load(); }
    bool is_ptt_mode() const { return m_ptt_mode.load(); }
    float volume() const { return m_volume.load(); }
    float mic_level() const { return m_mic_level.load(); }
    std::string room_key() const;

    void set_mic_muted(bool muted) { m_mic_muted.store(muted); }
    void set_deafened(bool deafened) { m_deafened.store(deafened); }
    void set_ptt_mode(bool ptt) { m_ptt_mode.store(ptt); }
    void set_ptt_vk(int vk) { m_ptt_vk.store(vk > 0 ? vk : 'V'); }
    void set_volume(float vol);
    void set_devices(const std::string& input_dev, const std::string& output_dev);

    static std::vector<std::string> list_input_devices();
    static std::vector<std::string> list_output_devices();

    /// Returns names of remote peers who sent voice audio recently (last ~350 ms).
    std::vector<std::string> active_speakers();

    /// Returns approximate number of peers heard from / active in the last 10 seconds.
    int peer_count();

private:
    struct PeerStream {
        std::deque<int16_t> samples;
        bool buffering = true;
        std::chrono::steady_clock::time_point last_audio{};
        std::chrono::steady_clock::time_point last_seen{};
    };

    void worker_loop();
    void send_packet(uint8_t type, const uint8_t* payload, size_t payload_len);
    void drain_incoming_udp();
    void process_capture();
    void process_playback();

    std::atomic<bool> m_active{false};
    std::atomic<bool> m_transmitting{false};
    std::atomic<bool> m_mic_muted{false};
    std::atomic<bool> m_deafened{false};
    std::atomic<bool> m_ptt_mode{true}; // Push-to-talk (V) by default so no surprise hot mic
    std::atomic<int> m_ptt_vk{'V'};
    std::atomic<float> m_volume{1.0f};
    std::atomic<float> m_mic_level{0.0f};

    std::thread m_worker;
    mutable std::mutex m_mtx;
    std::string m_server_host;
    int m_port = 7006;
    std::string m_room_key;
    std::string m_self_name;
    std::string m_input_device;
    std::string m_output_device;

    std::unordered_map<std::string, PeerStream> m_peers;
    std::vector<int16_t> m_capture_accum;

    uint32_t m_capture_dev = 0;
    uint32_t m_playback_dev = 0;
    uintptr_t m_sock = ~static_cast<uintptr_t>(0);
    std::vector<uint8_t> m_dst_addr_storage;
};

} // namespace client::netcode
