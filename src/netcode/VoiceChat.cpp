#include "netcode/VoiceChat.hpp"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#endif

namespace client::netcode {

namespace {

constexpr int kSampleRate = 16000;
constexpr int kFrameSamples = 320;      // 20 ms at 16 kHz mono
constexpr size_t kPrebufferSamples = kFrameSamples * 4;  // 80 ms jitter buffer (smooth, no robotic stutter)
constexpr size_t kMaxQueueSamples = kFrameSamples * 16;  // 320 ms max cap
constexpr float kOpenMicRmsThreshold = 260.0f;

std::string normalize_room_key(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c == '\r' || c == '\n') continue;
        out.push_back(static_cast<char>(std::tolower(c)));
        if (out.size() >= 64) break;
    }
    return out;
}

// ITU-T G.711 u-law decoder (kept only for backward compatibility with older clients)
int16_t ulaw_to_linear(uint8_t ulaw) {
    ulaw = static_cast<uint8_t>(~ulaw);
    int t = ((ulaw & 0x0F) << 3) + 0x84;
    t <<= ((ulaw & 0x70) >> 4);
    int sample = (ulaw & 0x80) ? (0x84 - t) : (t - 0x84);
    if (sample > 32767) sample = 32767;
    if (sample < -32768) sample = -32768;
    return static_cast<int16_t>(sample);
}

bool is_ptt_key_held(int vk) {
#ifdef _WIN32
    return (GetAsyncKeyState(vk > 0 ? vk : 'V') & 0x8000) != 0;
#else
    (void)vk;
    return false;
#endif
}

} // namespace

VoiceChat::VoiceChat() = default;

VoiceChat::~VoiceChat() {
    stop();
}

void VoiceChat::set_volume(float vol) {
    m_volume.store(std::clamp(vol, 0.0f, 2.0f));
}

void VoiceChat::set_devices(const std::string& input_dev, const std::string& output_dev) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_input_device = input_dev;
    m_output_device = output_dev;
}

std::vector<std::string> VoiceChat::list_input_devices() {
    std::vector<std::string> out;
    const int n = SDL_GetNumAudioDevices(1);
    for (int i = 0; i < n; ++i) {
        if (const char* name = SDL_GetAudioDeviceName(i, 1)) {
            if (name[0] != '\0') out.emplace_back(name);
        }
    }
    return out;
}

std::vector<std::string> VoiceChat::list_output_devices() {
    std::vector<std::string> out;
    const int n = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < n; ++i) {
        if (const char* name = SDL_GetAudioDeviceName(i, 0)) {
            if (name[0] != '\0') out.emplace_back(name);
        }
    }
    return out;
}

std::string VoiceChat::room_key() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_room_key;
}

std::vector<std::string> VoiceChat::active_speakers() {
    std::vector<std::string> out;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lk(m_mtx);
    for (const auto& [name, st] : m_peers) {
        if (st.last_audio.time_since_epoch().count() == 0) continue;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - st.last_audio).count();
        if (ms <= 350) {
            out.push_back(name);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

int VoiceChat::peer_count() {
    const auto now = std::chrono::steady_clock::now();
    int count = 0;
    std::lock_guard<std::mutex> lk(m_mtx);
    for (const auto& [name, st] : m_peers) {
        const auto sec = std::chrono::duration_cast<std::chrono::seconds>(now - st.last_seen).count();
        if (sec <= 10) ++count;
    }
    return count;
}

bool VoiceChat::start(
    const std::string& server_host,
    int port,
    const std::string& room_key_raw,
    const std::string& self_name
) {
    stop();

#ifndef _WIN32
    (void)server_host;
    (void)port;
    (void)room_key_raw;
    (void)self_name;
    return false;
#else
    const std::string norm_room = normalize_room_key(room_key_raw);
    if (server_host.empty() || norm_room.empty()) {
        return false;
    }

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    const std::string port_str = std::to_string(port > 0 ? port : 7006);
    addrinfo* res = nullptr;
    if (getaddrinfo(server_host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return false;
    }

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        freeaddrinfo(res);
        return false;
    }
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);

    m_dst_addr_storage.resize(sizeof(sockaddr_in));
    std::memcpy(m_dst_addr_storage.data(), res->ai_addr, sizeof(sockaddr_in));
    freeaddrinfo(res);

    m_sock = static_cast<uintptr_t>(s);

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_server_host = server_host;
        m_port = (port > 0 ? port : 7006);
        m_room_key = norm_room;
        m_self_name = self_name.size() > 32 ? self_name.substr(0, 32) : self_name;
        m_peers.clear();
        m_capture_accum.clear();
    }

    std::string in_dev;
    std::string out_dev;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        in_dev = m_input_device;
        out_dev = m_output_device;
    }

    // Open SDL2 playback device (16 kHz mono)
    SDL_AudioSpec want_pb{};
    SDL_AudioSpec have_pb{};
    want_pb.freq = kSampleRate;
    want_pb.format = AUDIO_S16LSB;
    want_pb.channels = 1;
    want_pb.samples = kFrameSamples;
    want_pb.callback = nullptr;
    m_playback_dev = static_cast<uint32_t>(SDL_OpenAudioDevice(out_dev.empty() ? nullptr : out_dev.c_str(), 0, &want_pb, &have_pb, 0));
    if (m_playback_dev == 0 && !out_dev.empty()) {
        m_playback_dev = static_cast<uint32_t>(SDL_OpenAudioDevice(nullptr, 0, &want_pb, &have_pb, 0));
    }
    if (m_playback_dev != 0) {
        SDL_PauseAudioDevice(static_cast<SDL_AudioDeviceID>(m_playback_dev), 0);
    }

    // Open SDL2 capture device (16 kHz mono)
    SDL_AudioSpec want_cap{};
    SDL_AudioSpec have_cap{};
    want_cap.freq = kSampleRate;
    want_cap.format = AUDIO_S16LSB;
    want_cap.channels = 1;
    want_cap.samples = kFrameSamples;
    want_cap.callback = nullptr;
    m_capture_dev = static_cast<uint32_t>(SDL_OpenAudioDevice(in_dev.empty() ? nullptr : in_dev.c_str(), 1, &want_cap, &have_cap, 0));
    if (m_capture_dev == 0 && !in_dev.empty()) {
        m_capture_dev = static_cast<uint32_t>(SDL_OpenAudioDevice(nullptr, 1, &want_cap, &have_cap, 0));
    }
    if (m_capture_dev != 0) {
        SDL_PauseAudioDevice(static_cast<SDL_AudioDeviceID>(m_capture_dev), 0);
    }

    m_transmitting.store(false);
    m_active.store(true);
    send_packet(1, nullptr, 0); // initial join/keepalive
    m_worker = std::thread(&VoiceChat::worker_loop, this);
    return true;
#endif
}

void VoiceChat::stop() {
    const bool was_active = m_active.exchange(false);
    m_transmitting.store(false);

    if (was_active) {
        send_packet(3, nullptr, 0); // leave
    }

    if (m_worker.joinable()) {
        m_worker.join();
    }

    if (m_capture_dev != 0) {
        SDL_CloseAudioDevice(static_cast<SDL_AudioDeviceID>(m_capture_dev));
        m_capture_dev = 0;
    }
    if (m_playback_dev != 0) {
        SDL_CloseAudioDevice(static_cast<SDL_AudioDeviceID>(m_playback_dev));
        m_playback_dev = 0;
    }

#ifdef _WIN32
    if (m_sock != ~static_cast<uintptr_t>(0)) {
        closesocket(static_cast<SOCKET>(m_sock));
        m_sock = ~static_cast<uintptr_t>(0);
    }
#endif

    std::lock_guard<std::mutex> lk(m_mtx);
    m_peers.clear();
    m_capture_accum.clear();
    m_dst_addr_storage.clear();
    m_room_key.clear();
}

void VoiceChat::send_packet(uint8_t type, const uint8_t* payload, size_t payload_len) {
#ifdef _WIN32
    if (m_sock == ~static_cast<uintptr_t>(0) || m_dst_addr_storage.size() < sizeof(sockaddr_in)) {
        return;
    }
    std::string rkey;
    std::string sname;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        rkey = m_room_key;
        sname = m_self_name;
    }
    if (rkey.empty() || rkey.size() > 64 || sname.size() > 32) {
        return;
    }
    const size_t total = 6 + rkey.size() + sname.size() + payload_len;
    if (total > 1400) return;

    std::vector<uint8_t> pkt(total);
    pkt[0] = 'S';
    pkt[1] = 'V';
    pkt[2] = type;
    pkt[3] = static_cast<uint8_t>(rkey.size());
    pkt[4] = static_cast<uint8_t>(sname.size());
    pkt[5] = (type == 2) ? 1 : 0; // flags=1 => lossless 16-bit LE PCM (16 kHz mono)
    std::memcpy(pkt.data() + 6, rkey.data(), rkey.size());
    if (!sname.empty()) {
        std::memcpy(pkt.data() + 6 + rkey.size(), sname.data(), sname.size());
    }
    if (payload && payload_len > 0) {
        std::memcpy(pkt.data() + 6 + rkey.size() + sname.size(), payload, payload_len);
    }

    sendto(
        static_cast<SOCKET>(m_sock),
        reinterpret_cast<const char*>(pkt.data()),
        static_cast<int>(pkt.size()),
        0,
        reinterpret_cast<const sockaddr*>(m_dst_addr_storage.data()),
        static_cast<int>(sizeof(sockaddr_in))
    );
#else
    (void)type;
    (void)payload;
    (void)payload_len;
#endif
}

void VoiceChat::drain_incoming_udp() {
#ifdef _WIN32
    if (m_sock == ~static_cast<uintptr_t>(0)) return;
    SOCKET s = static_cast<SOCKET>(m_sock);
    uint8_t buf[1500];
    const auto now = std::chrono::steady_clock::now();

    for (;;) {
        const int n = recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0, nullptr, nullptr);
        if (n <= 0) break;
        if (n < 6 || buf[0] != 'S' || buf[1] != 'V') continue;
        const uint8_t ptype = buf[2];
        const size_t rlen = buf[3];
        const size_t nlen = buf[4];
        if (rlen == 0 || rlen > 64 || nlen > 32 || static_cast<size_t>(n) < 6 + rlen + nlen) continue;
        if (ptype != 2) continue; // audio only

        const std::string sender(reinterpret_cast<const char*>(buf + 6 + rlen), nlen);
        const std::string key = sender.empty() ? std::string("Peer") : sender;
        const uint8_t* payload = buf + 6 + rlen + nlen;
        const size_t plen = static_cast<size_t>(n) - (6 + rlen + nlen);
        if (plen == 0 || plen > 1024) continue;

        if (m_deafened.load()) {
            std::lock_guard<std::mutex> lk(m_mtx);
            auto& peer = m_peers[key];
            peer.last_seen = now;
            peer.last_audio = now;
            continue;
        }

        std::lock_guard<std::mutex> lk(m_mtx);
        auto& peer = m_peers[key];
        peer.last_seen = now;
        peer.last_audio = now;
        const bool is_pcm16 = (buf[5] == 1);
        if (is_pcm16 && (plen % 2) == 0) {
            const size_t nsamples = plen / 2;
            for (size_t i = 0; i < nsamples; ++i) {
                int16_t s = 0;
                std::memcpy(&s, payload + i * 2, sizeof(int16_t));
                peer.samples.push_back(s);
            }
        } else {
            for (size_t i = 0; i < plen; ++i) {
                peer.samples.push_back(ulaw_to_linear(payload[i]));
            }
        }
        while (peer.samples.size() > kMaxQueueSamples) {
            peer.samples.pop_front();
        }
    }
#endif
}

void VoiceChat::process_capture() {
    if (m_capture_dev == 0) {
        m_transmitting.store(false);
        return;
    }

    const SDL_AudioDeviceID dev = static_cast<SDL_AudioDeviceID>(m_capture_dev);
    int16_t temp[kFrameSamples * 2];
    const uint32_t queued = SDL_GetQueuedAudioSize(dev);
    if (queued > 0) {
        const uint32_t to_read = std::min<uint32_t>(queued, sizeof(temp));
        const uint32_t got = SDL_DequeueAudio(dev, temp, to_read);
        const size_t nsamples = got / sizeof(int16_t);
        if (nsamples > 0) {
            m_capture_accum.insert(m_capture_accum.end(), temp, temp + nsamples);
        }
    }

    const bool muted = m_mic_muted.load() || m_deafened.load();
    const bool ptt = m_ptt_mode.load();
    const bool ptt_down = ptt && is_ptt_key_held(m_ptt_vk.load());

    static bool was_sending = false;
    static std::chrono::steady_clock::time_point last_voice_at{};
    // 1-pole 80 Hz high-pass filter state (cuts desk rumble, AC hum, and mic plosives)
    static float hp_prev_in = 0.0f;
    static float hp_prev_out = 0.0f;
    constexpr float kHpAlpha = 0.969f; // ~80 Hz cutoff at 16 kHz
    const auto now = std::chrono::steady_clock::now();

    bool sent_any = false;
    float peak_level = 0.0f;
    while (m_capture_accum.size() >= kFrameSamples) {
        int16_t frame_pcm[kFrameSamples];
        double sum_sq = 0.0;
        for (int i = 0; i < kFrameSamples; ++i) {
            const float x = static_cast<float>(m_capture_accum[static_cast<size_t>(i)]);
            const float y = kHpAlpha * (hp_prev_out + x - hp_prev_in);
            hp_prev_in = x;
            hp_prev_out = y;
            // Gentle soft limiter (tanh) so loud voices never clip or crackle
            const float norm = std::tanh(y / 28000.0f) * 28000.0f;
            const int16_t s = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(norm)), -32768, 32767));
            frame_pcm[i] = s;
            sum_sq += static_cast<double>(s) * static_cast<double>(s);
        }
        const float rms = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(kFrameSamples)));
        const float lvl = std::clamp(rms / 4500.0f, 0.0f, 1.0f);
        if (lvl > peak_level) peak_level = lvl;

        if (rms >= kOpenMicRmsThreshold) {
            last_voice_at = now;
        }
        const bool open_mic_active =
            last_voice_at.time_since_epoch().count() != 0 &&
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_voice_at).count() <= 250;
        const bool should_send = !muted && (ptt ? ptt_down : open_mic_active);

        if (should_send) {
            // Only apply a gentle 5 ms ramp on the FIRST frame of a new burst (not every packet!)
            if (!was_sending) {
                constexpr int kFadeSamples = 80;
                for (int i = 0; i < kFadeSamples; ++i) {
                    const float gain = static_cast<float>(i + 1) / static_cast<float>(kFadeSamples);
                    frame_pcm[i] = static_cast<int16_t>(std::lround(static_cast<float>(frame_pcm[i]) * gain));
                }
            }
            send_packet(2, reinterpret_cast<const uint8_t*>(frame_pcm), sizeof(frame_pcm));
            sent_any = true;
            was_sending = true;
        } else {
            was_sending = false;
        }
        m_capture_accum.erase(m_capture_accum.begin(), m_capture_accum.begin() + kFrameSamples);
    }

    if (peak_level > 0.0f) {
        m_mic_level.store(peak_level);
    } else {
        m_mic_level.store(m_mic_level.load() * 0.85f);
    }
    // Also reflect hold state promptly for PTT visual feedback
    m_transmitting.store(!muted && (sent_any || ptt_down));
}

void VoiceChat::process_playback() {
    if (m_playback_dev == 0 || m_deafened.load()) return;

    const SDL_AudioDeviceID dev = static_cast<SDL_AudioDeviceID>(m_playback_dev);
    // Keep playback queue low-latency (~80 ms) without starving
    const uint32_t queued = SDL_GetQueuedAudioSize(dev);
    if (queued >= static_cast<uint32_t>(kFrameSamples * sizeof(int16_t) * 4)) {
        return;
    }

    int32_t mix[kFrameSamples] = {};
    bool any_audio = false;
    const auto now = std::chrono::steady_clock::now();

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto it = m_peers.begin(); it != m_peers.end(); ) {
            PeerStream& st = it->second;
            if (st.buffering) {
                if (st.samples.size() >= kPrebufferSamples) {
                    st.buffering = false;
                }
            }
            if (!st.buffering && !st.samples.empty()) {
                const size_t avail = std::min<size_t>(st.samples.size(), kFrameSamples);
                for (size_t i = 0; i < avail; ++i) {
                    mix[i] += st.samples[i];
                }
                st.samples.erase(st.samples.begin(), st.samples.begin() + static_cast<ptrdiff_t>(avail));
                any_audio = true;
                if (st.samples.empty()) {
                    st.buffering = true;
                }
            }
            const auto idle_sec = std::chrono::duration_cast<std::chrono::seconds>(now - st.last_seen).count();
            if (idle_sec > 15 && st.samples.empty()) {
                it = m_peers.erase(it);
            } else {
                ++it;
            }
        }
    }

    if (any_audio) {
        const float vol = m_volume.load();
        int16_t out[kFrameSamples];
        for (int i = 0; i < kFrameSamples; ++i) {
            const float scaled = static_cast<float>(mix[i]) * vol;
            const float limited = std::tanh(scaled / 30000.0f) * 30000.0f;
            out[i] = static_cast<int16_t>(std::clamp(static_cast<int>(std::lround(limited)), -32768, 32767));
        }
        SDL_QueueAudio(dev, out, sizeof(out));
    }
}

void VoiceChat::worker_loop() {
    auto last_keepalive = std::chrono::steady_clock::now();
    while (m_active.load()) {
        drain_incoming_udp();
        process_capture();
        process_playback();

        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_keepalive).count() >= 2000) {
            send_packet(1, nullptr, 0);
            last_keepalive = now;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

} // namespace client::netcode
