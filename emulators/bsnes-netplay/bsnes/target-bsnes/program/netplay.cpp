#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <zlib.h>
#include <algorithm>
#include <atomic>
#include <csignal>
#include <deque>
#include <exception>
#include <vector>
#endif

auto Program::netplayMode(Netplay::Mode mode) -> void {
    if(netplay.mode == mode) return;
    if(mode == Netplay::Running || mode == Netplay::Stress) {
        // disable input when unfocused
        inputSettings.blockInput.setChecked();
    }
    netplay.mode = mode;
    presentation.updateNetplayMenuLock(mode == Netplay::Running || mode == Netplay::Stress);
}

auto Program::netplayApplyDeterministicSettings() -> void {
    emulator->configure("Hacks/Entropy", "None");
    emulator->configure("Hacks/Hotfixes", "true");
    emulator->configure("Hacks/CPU/Overclock", "100");
    emulator->configure("Hacks/CPU/FastMath", "false");
    emulator->configure("Hacks/PPU/Fast", "true");
    emulator->configure("Hacks/PPU/NoSpriteLimit", "false");
    emulator->configure("Hacks/PPU/NoVRAMBlocking", "false");
    emulator->configure("Hacks/PPU/RenderCycle", "512");
    emulator->configure("Hacks/DSP/Fast", "true");
    emulator->configure("Hacks/DSP/Cubic", "false");
    emulator->configure("Hacks/DSP/EchoShadow", "false");
    emulator->configure("Hacks/Coprocessor/DelayedSync", "true");
    emulator->configure("Hacks/Coprocessor/PreferHLE", "false");
    emulator->configure("Hacks/SA1/Overclock", "100");
    emulator->configure("Hacks/SuperFX/Overclock", "100");
}

namespace {
struct ReplayRecorder {
    FILE* fp = nullptr;
    uint32_t frames = 0;
    bool failed = false;
    void stop() {
        if (fp) {
            fflush(fp);
            fclose(fp);
            fp = nullptr;
        }
        frames = 0;
        failed = false;
    }
    void start(const string& path, const string& game, const string& p1, const string& p2, const serializer& state) {
        stop();
        if (!path || state.size() == 0) return;
#ifdef _WIN32
        std::wstring wpath;
        int wlen = MultiByteToWideChar(CP_UTF8, 0, (const char*)path, -1, nullptr, 0);
        if (wlen > 1) {
            wpath.resize(wlen - 1);
            MultiByteToWideChar(CP_UTF8, 0, (const char*)path, -1, wpath.data(), wlen);
            fp = _wfopen(wpath.c_str(), L"wb");
        }
        if (!fp) fp = fopen((const char*)path, "wb");
#else
        fp = fopen((const char*)path, "wb");
#endif
        if (!fp) return;
        static const char kMagic[8] = {'S','B','R','E','P','1',0,0};
        fwrite(kMagic, 1, 8, fp);
        auto esc = [](const string& in) -> string {
            string out;
            for (char c : in) {
                if (c == '"' || c == '\\') out.append('\\');
                else if (c == '\r' || c == '\n') continue;
                out.append(c);
            }
            return out;
        };
        time_t now = time(nullptr);
        struct tm tmBuf{};
#ifdef _WIN32
        localtime_s(&tmBuf, &now);
#else
        localtime_r(&now, &tmBuf);
#endif
        char ts[32] = {};
        strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M", &tmBuf);
        string hdr = {"{\"game\":\"", esc(game), "\",\"p1\":\"", esc(p1), "\",\"p2\":\"", esc(p2), "\",\"ts\":\"", ts, "\"}"};
        uint32_t hlen = (uint32_t)hdr.size();
        fwrite(&hlen, 4, 1, fp);
        fwrite(hdr.data(), 1, hlen, fp);
        uint32_t slen = (uint32_t)state.size();
        fwrite(&slen, 4, 1, fp);
        fwrite(state.data(), 1, slen, fp);
        fflush(fp);
    }
    void recordFrame(uint16_t b1, uint16_t b2) {
        if (!fp || failed) return;
        uint16_t rec[2] = {b1, b2};
        if (fwrite(rec, 2, 2, fp) != 2) {
            failed = true;
            return;
        }
        frames++;
        if ((frames % 60) == 0) fflush(fp);
    }
};

struct ReplayPlayer {
    FILE* fp = nullptr;
    bool paused = false;
    bool finished = false;
    bool spacePrev = false;
    uint32_t frame = 0;
    string p1;
    string p2;
    void stop() {
        if (fp) {
            fclose(fp);
            fp = nullptr;
        }
        paused = false;
        finished = false;
        frame = 0;
    }
};

ReplayRecorder g_replayRecorder;

struct MatchAutoDetector {
    uint32 frames = 0;
    uint32 p1Wins = 0;
    uint32 p2Wins = 0;
    bool roundActive = false;
    bool finished = false;
    bool prevP1RoundsInit = false;
    bool prevP2RoundsInit = false;
    uint8 prevP1Rounds = 0;
    uint8 prevP2Rounds = 0;

    auto reset() -> void {
        frames = 0;
        p1Wins = 0;
        p2Wins = 0;
        roundActive = false;
        finished = false;
        prevP1RoundsInit = false;
        prevP2RoundsInit = false;
        prevP1Rounds = 0;
        prevP2Rounds = 0;
    }

    auto emitWinner(Program& prog, const char* winner) -> void {
        if(finished || !prog.matchResultPath) return;
        finished = true;
        string content = {
            "winner=", winner, "\n",
            "frames=", frames, "\n",
            "p1_wins=", p1Wins, "\n",
            "p2_wins=", p2Wins, "\n"
        };
        string tmpPath = {prog.matchResultPath, ".tmp"};
        if(file::write(tmpPath, content)) {
            file::move(tmpPath, prog.matchResultPath);
        } else {
            file::write(prog.matchResultPath, content);
        }
        prog.showMessage({"AUTO-DETECT: ", winner, " WINS!"});
    }

    auto tick(Program& prog) -> void {
        if(finished || !prog.matchResultPath || !emulator || !emulator->loaded()) return;
        ++frames;
        if(frames < prog.matchMinFrames) return;

        // Mode 1: explicit round win counters
        if(prog.matchP1RoundsAddr != 0 && prog.matchP2RoundsAddr != 0) {
            const uint8 r1 = emulator->read(prog.matchP1RoundsAddr);
            const uint8 r2 = emulator->read(prog.matchP2RoundsAddr);
            if(!prevP1RoundsInit || !prevP2RoundsInit) {
                prevP1Rounds = r1;
                prevP2Rounds = r2;
                prevP1RoundsInit = true;
                prevP2RoundsInit = true;
                return;
            }
            p1Wins = r1;
            p2Wins = r2;
            if(r1 >= prog.matchRoundsToWin && r1 > prevP1Rounds && r1 <= 5) {
                emitWinner(prog, "P1");
            } else if(r2 >= prog.matchRoundsToWin && r2 > prevP2Rounds && r2 <= 5) {
                emitWinner(prog, "P2");
            }
            prevP1Rounds = r1;
            prevP2Rounds = r2;
            return;
        }

        // Mode 2: HP KO detection (works with just P1/P2 HP bytes)
        if(prog.matchP1HpAddr != 0 && prog.matchP2HpAddr != 0) {
            const uint8 hp1 = emulator->read(prog.matchP1HpAddr);
            const uint8 hp2 = emulator->read(prog.matchP2HpAddr);
            const uint32 maxHp = prog.matchMaxHp ? prog.matchMaxHp : 166u;
            const uint32 activeThresh = max(1u, maxHp / 2u);
            if(!roundActive) {
                if(hp1 >= activeThresh && hp1 <= maxHp && hp2 >= activeThresh && hp2 <= maxHp) {
                    roundActive = true;
                }
                return;
            }
            // Wait until a valid KO (one drops to 0 while the other is alive & within maxHp)
            if(hp1 == 0 && hp2 > 0 && hp2 <= maxHp) {
                roundActive = false;
                ++p2Wins;
                prog.showMessage({"Round -> P2 (", p1Wins, "-", p2Wins, ")"});
                if(p2Wins >= prog.matchRoundsToWin) {
                    emitWinner(prog, "P2");
                }
            } else if(hp2 == 0 && hp1 > 0 && hp1 <= maxHp) {
                roundActive = false;
                ++p1Wins;
                prog.showMessage({"Round -> P1 (", p1Wins, "-", p2Wins, ")"});
                if(p1Wins >= prog.matchRoundsToWin) {
                    emitWinner(prog, "P1");
                }
            }
        }
    }
};
MatchAutoDetector g_matchDetector;
ReplayPlayer g_replayPlayer;
uint16_t g_offlineReplayButtons[2] = {0, 0};
bool g_offlineReplayRecording = false;
} // namespace

auto Program::netplayStart(uint16 port, uint8 local, uint8 rollback, uint8 delay, vector<string>& remotes, vector<string> &spectators, bool detectDesyncs) -> void {
    if(netplay.mode != Netplay::Mode::Inactive) return;

    netplay.instance = {"p", port};
    netplayStartMs = chrono::millisecond();
    netplayHasAdvanced = false;
    netplayLastPort = port;
    netplayLastRollback = rollback;
    netplayLastDelay = delay;

    int numPlayers = remotes.size();

    // add local player
    if(local < 5) numPlayers++;

    const int inpBufferLength = numPlayers > 2 ? 5 : numPlayers;
    for(int i = 0; i < inpBufferLength; i++) {
        netplay.inputs.append(Netplay::Buttons());
    }

    // connect controllers
    emulator->connect(0, Netplay::Device::Gamepad);
    emulator->connect(1, numPlayers > 2 ? Netplay::Device::Multitap : Netplay::Device::Gamepad);

    // force deterministic emulator settings so all peers match
    netplayApplyDeterministicSettings();

    // power cycle with deterministic settings
    emulator->power();

    // calculate state size AFTER power with forced settings
    const serializer initSerial = emulator->serialize(0);
    const int stateSize = initSerial.size();
    if(local < numPlayers && replayRecordPath) {
        const string rGame = emulator->title() ? emulator->title() : string{"SNES"};
        const string rP1 = netplayP1Name ? netplayP1Name : string{"P1"};
        const string rP2 = netplayP2Name ? netplayP2Name : string{"P2"};
        // Save synchronized (portable) state without raw libco coroutine stacks
        // so replays work across process restarts and on other machines.
        const serializer portableInit = emulator->serialize(1);
        g_replayRecorder.start(replayRecordPath, rGame, rP1, rP2, portableInit.size() > 0 ? portableInit : initSerial);
        g_matchDetector.reset();
    }

    netplay.config.num_players = numPlayers;
    netplay.config.input_size = sizeof(Netplay::Buttons);
    netplay.config.state_size = stateSize;
    netplay.config.max_spectators = spectators.size();
    netplay.config.max_input_prediction_window = rollback;
    netplay.config.spectator_delay = 5 * 60;
    netplay.config.desync_detection = detectDesyncs;

    netplay.netStats.resize(inpBufferLength);
    netplayBeginDiagnostics(detectDesyncs);
    netplayReport({"session: ", emulator->title(), " port ", port, " local ", local, " players ", numPlayers,
        " rollback ", rollback, " delay ", delay, " state ", stateSize, " bytes",
        detectDesyncs ? "" : " (desync detection off)"});

    bool isSpectating = local >= numPlayers;

    gekko_create(&netplay.session, isSpectating ? GekkoSpectateSession : GekkoGameSession);
    gekko_start(netplay.session, &netplay.config);
    gekko_set_disconnect_timeout(netplay.session, 10000);
    gekko_net_adapter_set(netplay.session, gekko_default_adapter(port));

    if(!isSpectating) {
        // add all players in index order
        int remoteIdx = 0;
        for(int i = 0; i < numPlayers; i++) {
            auto peer = Netplay::Peer();
            if(i == local) {
                peer.type = GekkoLocalPlayer;
                peer.id = gekko_add_actor(netplay.session, GekkoLocalPlayer, nullptr);
            } else {
                peer.type = GekkoRemotePlayer;
                peer.conn.addr = remotes[remoteIdx++];
                auto addr = GekkoNetAddress{ (void*)peer.conn.addr.data(), peer.conn.addr.size() };
                peer.id = gekko_add_actor(netplay.session, GekkoRemotePlayer, &addr);
            }
            netplay.peers.append(peer);
        }
        gekko_set_local_delay(netplay.session, local, delay);

        // Online run-ahead (local only, never changes the synced game state)
        // Only allowed when delay > 0, capped at min(delay, 3).
        const uint maxRa = min((uint)max(0, delay), 3u);
        const uint rawRa = (netplayRunAhead >= 0) ? (uint)netplayRunAhead : settings.emulator.netplayRunAhead.frames;
        const uint runAheadFrames = min(rawRa, maxRa);
        netplay.stats.activeRunAhead = (uint8)runAheadFrames;
        if(runAheadFrames > 0) {
            gekko_set_runahead(netplay.session, (unsigned char)runAheadFrames);
            netplayReport({"run-ahead: ", runAheadFrames, " frame(s)"});
        }

        // add spectators
        for(int i = 0; i < spectators.size(); i++) {
            auto peer = Netplay::Peer();
            peer.type = GekkoSpectator;
            peer.conn.addr = spectators[i];
            auto addr = GekkoNetAddress{ (void*)peer.conn.addr.data(), peer.conn.addr.size() };
            peer.id = gekko_add_actor(netplay.session, GekkoSpectator, &addr);
            netplay.peers.append(peer);
        }
    } else {
        // spectator: connect to the host player
        auto peer = Netplay::Peer();
        peer.type = GekkoRemotePlayer;
        peer.conn.addr = remotes[0];
        auto addr = GekkoNetAddress{ (void*)peer.conn.addr.data(), peer.conn.addr.size() };
        peer.id = gekko_add_actor(netplay.session, GekkoRemotePlayer, &addr);
        netplay.peers.append(peer);
    }

    netplayMode(Netplay::Running);

    const uint64 hintStartMs = chrono::millisecond();
    netplay.chat.messages.append({"HOTKEYS: T=Chat  F1=Reset", hintStartMs, 20000});
    netplay.chat.messages.append({"Alt+Enter=Fullscreen  +/-=Vol", hintStartMs, 20000});
    netplay.chat.messages.append({"Backspace=Stats  Tab=Players", hintStartMs, 20000});
    netplay.chat.messages.append({"F2=Stats Detail  Shift+Tab=Run-ahead", hintStartMs, 20000});

#ifdef _WIN32
    if(netplayServerHost) {
        if(local == 0) {
            extern auto spectateStreamerStart(const string& host, const string& p1Name) -> void;
            spectateStreamerStart(netplayServerHost, netplayP1Name ? netplayP1Name : string{"PLAYER 1"});
        } else {
            extern auto spectateWatcherStart(const string& host, const string& p1Name) -> void;
            spectateWatcherStart(netplayServerHost, netplayP1Name ? netplayP1Name : string{"PLAYER 1"});
        }
    }
#endif

#ifdef _WIN32
    if(netplay.chat.sock != ~uintptr_t(0)) {
        closesocket((SOCKET)netplay.chat.sock);
        netplay.chat.sock = ~uintptr_t(0);
    }
    SOCKET cs = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if(cs != INVALID_SOCKET) {
        int opt = 1;
        setsockopt(cs, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
        u_long nb = 1;
        ioctlsocket(cs, FIONBIO, &nb);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons((u_short)(port + 20));
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if(bind(cs, (sockaddr*)&addr, sizeof(addr)) == 0) {
            netplay.chat.sock = (uintptr_t)cs;
            netplay.chat.bridgePort = (uint16)(port + 21);
        } else {
            closesocket(cs);
        }
    }
#endif
}

auto Program::netplayStop() -> void {
    if (netplay.mode == Netplay::Mode::Inactive) return;

    netplayMode(Netplay::Inactive);
    g_replayRecorder.stop();
    g_replayPlayer.stop();
    replayActive = false;
    
    gekko_destroy(&netplay.session);
    netplay.session = nullptr; 

    netplay.config = {};
    netplay.counter = 0;
    netplay.speedScale = 1.0;
    netplay.disconnected = false;
    netplay.spectating = false;
    netplay.disconnectReason = 0;
    netplay.disconnectTimeMs = 0;

    netplay.peers.reset();
    netplay.inputs.reset();
    netplay.netStats.reset();
    netplay.stateCache.reset();
    netplay.checksumRanges.reset();
    netplay.chat.typing = false;
    netplay.chat.input = "";
    netplay.chat.messages.reset();
    netplay.stats = {};
#ifdef _WIN32
    extern auto spectateStreamerStop() -> void;
    extern auto spectateReceiverStop() -> void;
    extern auto spectateWatcherStop() -> void;
    spectateStreamerStop();
    spectateReceiverStop();
    spectateWatcherStop();
    if(netplay.chat.sock != ~uintptr_t(0)) {
        closesocket((SOCKET)netplay.chat.sock);
        netplay.chat.sock = ~uintptr_t(0);
    }
#endif
    netplayLogger.stop();

    inputSettings.pauseEmulation.setChecked();

    video.setBlocking(false);
    audio.setBlocking(settings.audio.blocking);
    program.mute &= ~Mute::Always;

    // restore normal audio speed
    Emulator::audio.setSpeedScale(1.0);
}

auto Program::netplayRun() -> bool {
    if (netplay.mode != Netplay::Mode::Running && netplay.mode != Netplay::Mode::Stress) return false;

    if(netplay.mode == Netplay::Running && netplay.disconnected) {
        audio.clear();
        viewportRefresh();
        usleep(16 * 1000);
        const uint64 elapsedMs = chrono::millisecond() - netplay.disconnectTimeMs;
        bool confirm = false;
#ifdef _WIN32
        if(focused()) {
            confirm = ((GetAsyncKeyState(VK_RETURN) & 0x8000) != 0)
                   || ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0)
                   || ((GetAsyncKeyState(VK_SPACE)  & 0x8000) != 0);
        }
#endif
        if(confirm || elapsedMs >= 5000) {
            netplayStop();
            quit();
            return true;
        }
        return true;
    }

    if(netplay.mode == Netplay::Running && replayActive) {
#ifdef _WIN32
        const bool escDown = focused() && g_replayPlayer.frame > 15 && ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0);
        const bool spDown  = focused() && ((GetAsyncKeyState(VK_SPACE)  & 0x8000) != 0);
        if(escDown) {
            netplayStop();
            quit();
            return true;
        }
        if(spDown && !g_replayPlayer.spacePrev && !g_replayPlayer.finished) {
            g_replayPlayer.paused = !g_replayPlayer.paused;
            showMessage(g_replayPlayer.paused ? "Replay Paused (Space=Resume)" : "Replay Resumed");
        }
        g_replayPlayer.spacePrev = spDown;
#endif
        if(g_replayPlayer.paused || g_replayPlayer.finished) {
            audio.clear();
            viewportRefresh();
            usleep(16 * 1000);
            return true;
        }
        uint16_t rec[2] = {0, 0};
        if(!g_replayPlayer.fp || fread(rec, 2, 2, g_replayPlayer.fp) != 2) {
            g_replayPlayer.finished = true;
            showMessage("Replay Finished (Esc=Close)");
            return true;
        }
        if(netplay.inputs.size() >= 2) {
            netplay.inputs[0].u.value = rec[0];
            netplay.inputs[1].u.value = rec[1];
        }
        emulator->run();
        g_replayPlayer.frame++;
        return true;
    }

#ifdef _WIN32
    if(netplay.mode == Netplay::Running && netplay.spectating) {
        extern auto spectateRunFrame(Program& prog) -> void;
        spectateRunFrame(*this);
        return true;
    }
#endif

    if(netplay.mode == Netplay::Running) {
        gekko_network_poll(netplay.session);
        if(!netplay.spectating && netplayConnMode == "P2P" && !netplayFallbackUsed && !netplayHasAdvanced
        && netplayServerHost && (chrono::millisecond() - netplayStartMs) >= 3500) {
            netplayFallbackUsed = true;
            netplayConnMode = "RELAY";
            const uint16 fbPort = netplayLastPort;
            const uint8 fbLocal = netplayLocalPlayer;
            const uint8 fbRollback = netplayLastRollback;
            const uint8 fbDelay = netplayLastDelay;
            const string relayAddr = {netplayServerHost, ":7005"};
            netplayStop();
            netplayPeers.reset();
            netplayPeers.append(relayAddr);
            vector<string> emptySpecs;
            netplayStart(fbPort, fbLocal, fbRollback, fbDelay, netplayPeers, emptySpecs, true);
            showMessage("P2P blocked - auto-switched to Relay!");
            netplay.chat.messages.append({"P2P blocked - switched to Relay!", chrono::millisecond(), 6000});
            return true;
        }
    }

    netplay.counter++;

    if(stressTestFrameLimit && netplay.counter >= stressTestFrameLimit) {
        netplayLogger.log({"[netplay] finished after ", netplay.counter, " frames, ",
            netplay.desyncCount, " local resim desync(s), final checksum ", hex(netplay.lastChecksum, 8L), "\n"});
        netplayStop();
        quit();
        return true;
    }

    if(netplay.mode == Netplay::Running) {
        netplayTimesync();
    }

    for(int i = 0; i < netplay.peers.size(); i++) {
        auto& peer = netplay.peers[i];
        switch(peer.type) {
        case GekkoLocalPlayer: {
            Netplay::Buttons input = {};
            if(netplay.mode == Netplay::Stress) {
                input = netplayRandomInput(peer.id);
            } else {
                netplayPollLocalInput(input);
            }
            gekko_add_local_input(netplay.session, peer.id, &input);
            break;
        }
        case GekkoRemotePlayer:
            gekko_network_stats(netplay.session, peer.id, &netplay.netStats[peer.id]);
            break;
        case GekkoSpectator:
            break;
        }
    }
    
    int count = 0;
    auto events = gekko_session_events(netplay.session, &count);
    for(int i = 0; i < count; i++) {
        auto event = events[i];
        switch(event->type) {
        case GekkoPlayerDisconnected:
            showMessage("Match Ended - Connection Lost");
            netplayLogger.log({"[netplay] peer disconnected: ", event->data.disconnected.handle, "\n"});
            if(!netplay.disconnected) {
                netplay.disconnected = true;
                netplay.disconnectReason = 2;
                netplay.disconnectTimeMs = chrono::millisecond();
            }
            break;
        case GekkoPlayerConnected:
            showMessage({"Peer Connected: ", event->data.connected.handle});
            netplayLogger.log({"[netplay] peer connected: ", event->data.connected.handle, "\n"});
            break;
        case GekkoSessionStarted:
            showMessage({"Netplay Session Started"});
            netplayLogger.log("[netplay] session started\n");
            break;
        case GekkoDesyncDetected: {
            auto& desync = event->data.desynced;
            showMessage({"Desync Detected! Frame: ", desync.frame, " Peer: ", desync.remote_handle});
            netplayReport({"cross-peer desync frame ", desync.frame, " peer ", desync.remote_handle,
                " local ", hex(desync.local_checksum, 8L), " remote ", hex(desync.remote_checksum, 8L)});

            uint slotIndex = netplay.stateCache.size() ? (uint)desync.frame % netplay.stateCache.size() : 0;
            if(netplay.stateCache.size() && netplay.stateCache[slotIndex].valid
            && netplay.stateCache[slotIndex].frame == desync.frame) {
                if(++netplay.crossPeerDesyncCount <= Netplay::DesyncDumpLimit) {
                    netplayDumpState(desync.frame, "netplay-local", desync.local_checksum, netplay.stateCache[slotIndex].data);
                }
            } else {
                netplayReport({"  frame ", desync.frame, " state no longer cached"});
            }
            break;
        }
        default:
            break;
        }
    }

    count = 0;
    auto updates = gekko_update_session(netplay.session, &count);
    // GekkoNet run-ahead: after the real frame it saves a scratch state, simulates
    // N speculative frames (only the last one is shown/heard) and reloads that state
    // at the start of the next update. Speculative frames must never feed the
    // spectator stream, the desync cache, or the rollback stats.
    bool inRunahead = false;
    bool didAdvance = false;
    bool didDisplayFrame = false;
    for (int i = 0; i < count; i++) {
        auto ev = updates[i];
        auto serial = serializer();
        auto* next = (i + 1 < count) ? updates[i + 1] : nullptr;

        switch (ev->type) {
        case GekkoSaveEvent:
            serial = emulator->serialize(0);
            if(next && next->type == GekkoAdvanceEvent && !next->data.adv.rolling_back
            && next->data.adv.frame == ev->data.save.frame) {
                // run-ahead scratch save (a normal save is followed by the next frame)
                inRunahead = true;
                *ev->data.save.checksum = 0;
                *ev->data.save.state_len = serial.size();
                memcpy(ev->data.save.state, serial.data(), serial.size());
                break;
            }
            *ev->data.save.checksum = netplay.detectDesyncs ? netplayStateChecksum(serial.data(), serial.size()) : 0;
            *ev->data.save.state_len = serial.size();
            memcpy(ev->data.save.state, serial.data(), serial.size());
            netplayCacheState(ev->data.save.frame, *ev->data.save.checksum, serial.data(), serial.size());
            break;
        case GekkoLoadEvent:
            serial = serializer(ev->data.load.state, ev->data.load.state_len);
            emulator->unserialize(serial);
            if(next && next->type == GekkoAdvanceEvent && !next->data.adv.rolling_back) {
                // run-ahead rewind back to the real frame: not a rollback
                break;
            }
            program.mute |= Mute::Always;
            emulator->setRollback(true);
            netplay.stats.resimCount++;
            break;
        case GekkoAdvanceEvent: {
            const bool speculative = inRunahead && !ev->data.adv.rolling_back;
            // hide the real frame and all but the last speculative frame
            emulator->setRunAhead(!ev->data.adv.rolling_back && ev->data.adv.running_ahead);
            if (!ev->data.adv.rolling_back) {
                emulator->setRollback(false);
                program.mute &= ~Mute::Always;
            }
            if (!ev->data.adv.rolling_back && !speculative) {
                if(netplay.stats.resimCount > 0) {
                    netplay.stats.rollbackFrames = netplay.stats.resimCount;
                    netplay.stats.resimCount = 0;
                } else {
                    netplay.stats.rollbackFrames = 0;
                }
            }
            memcpy(netplay.inputs.data(), ev->data.adv.inputs, sizeof(Netplay::Buttons) * netplay.config.num_players);
#ifdef _WIN32
            if(netplayLocalPlayer == 0 && !netplay.spectating && netplayServerHost && !speculative) {
                extern auto spectateHostBeforeRun(uint32_t frame, uint16_t b1, uint16_t b2, bool rollingBack) -> void;
                const uint16_t b1 = (uint16_t)netplay.inputs[0].u.value;
                const uint16_t b2 = (netplay.config.num_players > 1) ? (uint16_t)netplay.inputs[1].u.value : 0;
                spectateHostBeforeRun((uint32_t)ev->data.adv.frame, b1, b2, ev->data.adv.rolling_back);
            }
#endif
            bool resetTriggered = false;
            for(uint i = 0; i < netplay.config.num_players; ++i) {
                if(netplay.inputs[i].u.btn.reset) {
                    resetTriggered = true;
                    break;
                }
            }
            if(resetTriggered) {
                emulator->reset();
                if(!ev->data.adv.rolling_back && !speculative) {
                    showMessage("Game Reset (Netplay Sync)");
                }
            }
            emulator->run();
            didAdvance = true;
            if(!ev->data.adv.rolling_back && !ev->data.adv.running_ahead) {
                didDisplayFrame = true;
                netplayHasAdvanced = true;
                const uint16_t rb1 = (uint16_t)netplay.inputs[0].u.value;
                const uint16_t rb2 = (netplay.config.num_players > 1) ? (uint16_t)netplay.inputs[1].u.value : 0;
                g_replayRecorder.recordFrame(rb1, rb2);
                g_matchDetector.tick(*this);
            }
            break;
        }
        }
    }
    emulator->setRunAhead(false);
    if(netplay.mode == Netplay::Running) {
        if(!didAdvance) {
            // GekkoNet stalled waiting for peer: avoid 5000+ loops/sec spin
            usleep(1000);
        } else if(didDisplayFrame) {
            const uint64 nowUs = chrono::microsecond();
            if(netplay.stats.lastFrameUs != 0 && nowUs > netplay.stats.lastFrameUs) {
                netplay.stats.ftSumMs += double(nowUs - netplay.stats.lastFrameUs) / 1000.0;
                netplay.stats.ftCount++;
            }
            netplay.stats.lastFrameUs = nowUs;
        }
    }
    return true;
}
auto Program::netplayPollLocalInput(Netplay::Buttons &localInput) -> void {
    localInput.u.value = 0;
#ifdef _WIN32
    static bool f1Prev = false;
    const bool f1Down = (GetAsyncKeyState(VK_F1) & 0x8000) != 0;
    const bool f1Edge = focused() && !netplay.chat.typing && f1Down && !f1Prev;
    f1Prev = f1Down;
    if(f1Edge) localInput.u.btn.reset = 1;
#endif
    if(netplay.chat.typing) return;
#ifdef _WIN32
    if((GetAsyncKeyState(VK_MENU) & 0x8000) != 0 && (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0) {
        netplay.chat.blockUntilCloseKeyUp = true;
        return;
    }
    if(netplay.chat.blockUntilCloseKeyUp) {
        const bool retDown = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
        const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if(retDown || escDown) return;
        netplay.chat.blockUntilCloseKeyUp = false;
    }
#endif
    if (focused() || inputSettings.allowInput().checked()) {
        inputManager.poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::B)) localInput.u.btn.b = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::Y)) localInput.u.btn.y = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::Select)) localInput.u.btn.select = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::Start)) localInput.u.btn.start = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::Up)) localInput.u.btn.up = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::Down)) localInput.u.btn.down = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::Left)) localInput.u.btn.left = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::Right)) localInput.u.btn.right = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::A)) localInput.u.btn.a = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::X)) localInput.u.btn.x = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::L)) localInput.u.btn.l = mapping->poll();
        if (auto mapping = inputManager.mapping(0, 1, Netplay::SnesButton::R)) localInput.u.btn.r = mapping->poll();
    }
}

auto Program::netplayGetInput(uint port, uint device, uint button) -> int16 {
    if(device == Netplay::Device::Multitap) {
        port += (button / Netplay::SnesButton::Count);
        button = button % Netplay::SnesButton::Count;
    }

    switch (button) {
        case Netplay::SnesButton::B: return netplay.inputs[port].u.btn.b;
        case Netplay::SnesButton::Y: return netplay.inputs[port].u.btn.y;
        case Netplay::SnesButton::Select: return netplay.inputs[port].u.btn.select;
        case Netplay::SnesButton::Start: return netplay.inputs[port].u.btn.start;
        case Netplay::SnesButton::Up: return netplay.inputs[port].u.btn.up;
        case Netplay::SnesButton::Down: return netplay.inputs[port].u.btn.down;
        case Netplay::SnesButton::Left: return netplay.inputs[port].u.btn.left;
        case Netplay::SnesButton::Right: return netplay.inputs[port].u.btn.right;
        case Netplay::SnesButton::A: return netplay.inputs[port].u.btn.a;
        case Netplay::SnesButton::X: return netplay.inputs[port].u.btn.x;
        case Netplay::SnesButton::L: return netplay.inputs[port].u.btn.l;
        case Netplay::SnesButton::R: return netplay.inputs[port].u.btn.r;
    default:
        return 0;
    }
}

auto Program::netplayTimesync() -> void {
    const float DEADZONE = 0.5f;
    const double STRENGTH = 0.002;
    const double MIN_SPEED = 0.99;
    const double MAX_SPEED = 1.01;
    const double LERP = 0.15;

    float framesAhead = gekko_frames_ahead(netplay.session);

    double targetScale = 1.0;
    if(framesAhead >= DEADZONE || framesAhead <= -DEADZONE) {
        targetScale = 1.0 + framesAhead * STRENGTH;
        targetScale = max(MIN_SPEED, min(MAX_SPEED, targetScale));
    }

    netplay.speedScale += (targetScale - netplay.speedScale) * LERP;
    Emulator::audio.setSpeedScale(netplay.speedScale);
}

auto Program::netplayPollChat() -> void {
#ifdef _WIN32
    // 1. Poll incoming chat lines from rollback_client.exe
    if(netplay.chat.sock != ~uintptr_t(0)) {
        SOCKET s = (SOCKET)netplay.chat.sock;
        char buf[512];
        for(;;) {
            int n = recvfrom(s, buf, sizeof(buf) - 1, 0, nullptr, nullptr);
            if(n <= 0) break;
            buf[n] = '\0';
            string msg{buf};
            if(msg.beginsWith("SYS_DISCONNECT:")) {
                if(!netplay.disconnected) {
                    netplay.disconnected = true;
                    netplay.disconnectReason = 1;
                    netplay.disconnectTimeMs = chrono::millisecond();
                    showMessage("Match Ended - Opponent Closed Window");
                }
                continue;
            }
            netplay.chat.messages.append({msg, chrono::millisecond(), 7000});
            if(netplay.chat.messages.size() > 10) {
                netplay.chat.messages.removeLeft();
            }
        }
    }

    if(!focused()) return;

    static bool prevKeys[256] = {};
    auto keyPressedEdge = [&](int vk) -> bool {
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool edge = down && !prevKeys[vk];
        prevKeys[vk] = down;
        return edge;
    };
    // Update edge state for all keys used
    bool tEdge = keyPressedEdge('T');
    bool f2Edge = keyPressedEdge(VK_F2);
    bool tabEdge = keyPressedEdge(VK_TAB);
    bool escEdge = keyPressedEdge(VK_ESCAPE);
    bool retEdge = keyPressedEdge(VK_RETURN);
    bool bsEdge = keyPressedEdge(VK_BACK);

    if(!netplay.chat.typing) {
        if(bsEdge) {
            netplay.stats.showStatsHud = !netplay.stats.showStatsHud;
            showMessage(netplay.stats.showStatsHud ? "Stats HUD: On" : "Stats HUD: Off");
        }
        bool shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        if(tabEdge && shiftDown) {
            if(!netplay.spectating && netplay.session) {
                const uint maxRa = min((uint)netplayDelay, 3u);
                if(maxRa == 0) {
                    showMessage("Run-ahead unavailable (Delay = 0)");
                } else {
                    netplay.stats.activeRunAhead = (uint8)((netplay.stats.activeRunAhead + 1) % (maxRa + 1));
                    gekko_set_runahead(netplay.session, (unsigned char)netplay.stats.activeRunAhead);
                    netplay.stats.lastHudMs = 0;
                    showMessage({"Run-ahead: ", (uint)netplay.stats.activeRunAhead, "f"});
                }
            }
        } else if(tabEdge) {
            netplay.stats.showPlayersHud = !netplay.stats.showPlayersHud;
            showMessage(netplay.stats.showPlayersHud ? "Players HUD: On" : "Players HUD: Off");
        }
        if(f2Edge) {
            netplay.stats.hudMode = (netplay.stats.hudMode == 0) ? 1 : 0;
            netplay.stats.showStatsHud = true;
            showMessage(netplay.stats.hudMode == 0 ? "Stats HUD: Discrete" : "Stats HUD: Detailed");
        }
        // Sync key table while not typing so opening chat doesn't replay old edges
        for(int vk = 0x20; vk <= 0xDF; ++vk) {
            if(vk == 'T' || vk == VK_ESCAPE || vk == VK_RETURN || vk == VK_BACK) continue;
            prevKeys[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
        }
        bool altDown = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
        bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        if(tEdge && !altDown && !ctrlDown) {
            netplay.chat.typing = true;
            netplay.chat.input = "";
        }
        return;
    }

    if(escEdge) {
        netplay.chat.typing = false;
        netplay.chat.blockUntilCloseKeyUp = true;
        netplay.chat.input = "";
        return;
    }
    if(retEdge) {
        if(netplay.chat.input.size() > 0 && netplay.chat.sock != ~uintptr_t(0)) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(netplay.chat.bridgePort);
            dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            string payload = {"CHAT:", netplay.chat.input};
            sendto((SOCKET)netplay.chat.sock, payload.data(), (int)payload.size(), 0, (sockaddr*)&dst, sizeof(dst));
        }
        netplay.chat.typing = false;
        netplay.chat.blockUntilCloseKeyUp = true;
        netplay.chat.input = "";
        return;
    }
    static uint64 bsHoldStartMs = 0;
    static uint64 bsLastRepeatMs = 0;
    const bool bsDown = (GetAsyncKeyState(VK_BACK) & 0x8000) != 0;
    bool bsRepeat = false;
    if(bsEdge) {
        bsHoldStartMs = chrono::millisecond();
        bsLastRepeatMs = bsHoldStartMs;
    } else if(bsDown) {
        const uint64 nowMs = chrono::millisecond();
        if(nowMs - bsHoldStartMs >= 350 && nowMs - bsLastRepeatMs >= 40) {
            bsRepeat = true;
            bsLastRepeatMs = nowMs;
        }
    } else {
        bsHoldStartMs = 0;
    }
    static int repeatVk = 0;
    static uint64 repeatStartMs = 0;
    static uint64 repeatLastMs = 0;

    if(bsEdge || bsRepeat) {
        repeatVk = 0;
        while(netplay.chat.input.size() > 0) {
            uint8_t last = (uint8_t)netplay.chat.input[netplay.chat.input.size() - 1];
            netplay.chat.input.resize(netplay.chat.input.size() - 1);
            if((last & 0xC0) != 0x80) break;
        }
        return;
    }

    const uint64 nowMs = chrono::millisecond();
    if(repeatVk != 0 && (GetAsyncKeyState(repeatVk) & 0x8000) == 0) {
        repeatVk = 0;
    }
    int firedRepeatVk = 0;
    if(repeatVk != 0 && nowMs - repeatStartMs >= 350 && nowMs - repeatLastMs >= 40) {
        firedRepeatVk = repeatVk;
        repeatLastMs = nowMs;
    }

    BYTE kbState[256] = {};
    GetKeyboardState(kbState);
    for(int vk = 0x20; vk <= 0xDF; ++vk) {
        if(vk == VK_ESCAPE || vk == VK_RETURN || vk == VK_BACK) continue;
        if(vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_CAPITAL) continue;
        if(vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU) continue;
        const bool pressed = (vk == 'T') ? tEdge : keyPressedEdge(vk);
        const bool repeating = (vk == firedRepeatVk);
        if(!pressed && !repeating) continue;
        if(netplay.chat.input.size() >= 90) break;
        wchar_t wbuf[4] = {};
        const int rc = ToUnicode((UINT)vk, MapVirtualKeyA((UINT)vk, MAPVK_VK_TO_VSC), kbState, wbuf, 4, 0);
        if(rc > 0) {
            if(pressed) {
                repeatVk = vk;
                repeatStartMs = nowMs;
                repeatLastMs = nowMs;
            }
            char u8[16] = {};
            const int u8len = WideCharToMultiByte(CP_UTF8, 0, wbuf, rc, u8, sizeof(u8) - 1, nullptr, nullptr);
            for(int ui = 0; ui < u8len; ++ui) {
                uint8_t b = (uint8_t)u8[ui];
                if(b >= 32 && b != 127 && netplay.chat.input.size() < 90) {
                    netplay.chat.input.append((char)b);
                }
            }
        }
    }
#endif
}

namespace {

void osdGlyph5x7(char c, uint8_t rows[7]) {
    static const uint8_t empty[7] = {0,0,0,0,0,0,0};
    memcpy(rows, empty, 7);
    if(c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    switch(c) {
        case 'A': { uint8_t g[7]={14,17,17,31,17,17,17}; memcpy(rows,g,7); break; }
        case 'B': { uint8_t g[7]={30,17,17,30,17,17,30}; memcpy(rows,g,7); break; }
        case 'C': { uint8_t g[7]={14,17,16,16,16,17,14}; memcpy(rows,g,7); break; }
        case 'D': { uint8_t g[7]={30,17,17,17,17,17,30}; memcpy(rows,g,7); break; }
        case 'E': { uint8_t g[7]={31,16,16,30,16,16,31}; memcpy(rows,g,7); break; }
        case 'F': { uint8_t g[7]={31,16,16,30,16,16,16}; memcpy(rows,g,7); break; }
        case 'G': { uint8_t g[7]={14,17,16,23,17,17,15}; memcpy(rows,g,7); break; }
        case 'H': { uint8_t g[7]={17,17,17,31,17,17,17}; memcpy(rows,g,7); break; }
        case 'I': { uint8_t g[7]={14, 4, 4, 4, 4, 4,14}; memcpy(rows,g,7); break; }
        case 'J': { uint8_t g[7]={ 7, 2, 2, 2,18,18,12}; memcpy(rows,g,7); break; }
        case 'K': { uint8_t g[7]={17,18,20,24,20,18,17}; memcpy(rows,g,7); break; }
        case 'L': { uint8_t g[7]={16,16,16,16,16,16,31}; memcpy(rows,g,7); break; }
        case 'M': { uint8_t g[7]={17,27,21,21,17,17,17}; memcpy(rows,g,7); break; }
        case 'N': { uint8_t g[7]={17,25,21,19,17,17,17}; memcpy(rows,g,7); break; }
        case 'O': { uint8_t g[7]={14,17,17,17,17,17,14}; memcpy(rows,g,7); break; }
        case 'P': { uint8_t g[7]={30,17,17,30,16,16,16}; memcpy(rows,g,7); break; }
        case 'Q': { uint8_t g[7]={14,17,17,17,21,18,13}; memcpy(rows,g,7); break; }
        case 'R': { uint8_t g[7]={30,17,17,30,20,18,17}; memcpy(rows,g,7); break; }
        case 'S': { uint8_t g[7]={15,16,16,14, 1, 1,30}; memcpy(rows,g,7); break; }
        case 'T': { uint8_t g[7]={31, 4, 4, 4, 4, 4, 4}; memcpy(rows,g,7); break; }
        case 'U': { uint8_t g[7]={17,17,17,17,17,17,14}; memcpy(rows,g,7); break; }
        case 'V': { uint8_t g[7]={17,17,17,17,17,10, 4}; memcpy(rows,g,7); break; }
        case 'W': { uint8_t g[7]={17,17,17,21,21,27,17}; memcpy(rows,g,7); break; }
        case 'X': { uint8_t g[7]={17,17,10, 4,10,17,17}; memcpy(rows,g,7); break; }
        case 'Y': { uint8_t g[7]={17,17,10, 4, 4, 4, 4}; memcpy(rows,g,7); break; }
        case 'Z': { uint8_t g[7]={31, 1, 2, 4, 8,16,31}; memcpy(rows,g,7); break; }
        case '0': { uint8_t g[7]={14,17,19,21,25,17,14}; memcpy(rows,g,7); break; }
        case '1': { uint8_t g[7]={ 4,12, 4, 4, 4, 4,14}; memcpy(rows,g,7); break; }
        case '2': { uint8_t g[7]={14,17, 1, 6, 8,16,31}; memcpy(rows,g,7); break; }
        case '3': { uint8_t g[7]={30, 1, 1,14, 1, 1,30}; memcpy(rows,g,7); break; }
        case '4': { uint8_t g[7]={ 2, 6,10,18,31, 2, 2}; memcpy(rows,g,7); break; }
        case '5': { uint8_t g[7]={31,16,30, 1, 1,17,14}; memcpy(rows,g,7); break; }
        case '6': { uint8_t g[7]={14,16,30,17,17,17,14}; memcpy(rows,g,7); break; }
        case '7': { uint8_t g[7]={31, 1, 2, 4, 8, 8, 8}; memcpy(rows,g,7); break; }
        case '8': { uint8_t g[7]={14,17,17,14,17,17,14}; memcpy(rows,g,7); break; }
        case '9': { uint8_t g[7]={14,17,17,15, 1, 2,12}; memcpy(rows,g,7); break; }
        case ':': { uint8_t g[7]={ 0, 4, 4, 0, 4, 4, 0}; memcpy(rows,g,7); break; }
        case '.': { uint8_t g[7]={ 0, 0, 0, 0, 0, 4, 4}; memcpy(rows,g,7); break; }
        case ',': { uint8_t g[7]={ 0, 0, 0, 0, 0, 4, 8}; memcpy(rows,g,7); break; }
        case '!': { uint8_t g[7]={ 4, 4, 4, 4, 4, 0, 4}; memcpy(rows,g,7); break; }
        case '?': { uint8_t g[7]={14,17, 1, 6, 4, 0, 4}; memcpy(rows,g,7); break; }
        case '-': { uint8_t g[7]={ 0, 0, 0,14, 0, 0, 0}; memcpy(rows,g,7); break; }
        case '_': { uint8_t g[7]={ 0, 0, 0, 0, 0, 0,31}; memcpy(rows,g,7); break; }
        case '/': { uint8_t g[7]={ 1, 2, 2, 4, 8, 8,16}; memcpy(rows,g,7); break; }
        case '(': { uint8_t g[7]={ 2, 4, 8, 8, 8, 4, 2}; memcpy(rows,g,7); break; }
        case ')': { uint8_t g[7]={ 8, 4, 2, 2, 2, 4, 8}; memcpy(rows,g,7); break; }
        default: break;
    }
}

void osdDrawText(
    uint32_t* output, uint stride, uint width, uint height,
    uint x0, uint y0, uint sc, uint32_t col, const string& txt, bool shadow = false
) {
    const uint charW = 6 * sc;
    for(uint ci = 0; ci < (uint)txt.size(); ++ci) {
        const uint lx = x0 + ci * charW;
        if(lx + 5 * sc >= width) break;
        uint8_t rows[7];
        osdGlyph5x7(txt[ci], rows);
        for(uint ry = 0; ry < 7; ++ry) {
            for(uint rx = 0; rx < 5; ++rx) {
                if(!(rows[ry] & (16 >> rx))) continue;
                for(uint sy = 0; sy < sc; ++sy) {
                    const uint py = y0 + ry * sc + sy;
                    if(py >= height) continue;
                    uint32_t* prow = output + py * stride;
                    for(uint sx = 0; sx < sc; ++sx) {
                        const uint px = lx + rx * sc + sx;
                        if(px >= width) continue;
                        if(shadow && px + sc < width && py + sc < height) {
                            output[(py + sc) * stride + (px + sc)] = 0xFF000000u;
                        }
                        prow[px] = col;
                    }
                }
            }
        }
    }
}

void osdGlyph3x5(char c, uint8_t rows[5]) {
    static const uint8_t empty[5] = {0,0,0,0,0};
    memcpy(rows, empty, 5);
    if(c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    switch(c) {
        case 'A': { uint8_t g[5]={2,5,7,5,5}; memcpy(rows,g,5); break; }
        case 'B': { uint8_t g[5]={6,5,6,5,6}; memcpy(rows,g,5); break; }
        case 'C': { uint8_t g[5]={7,4,4,4,7}; memcpy(rows,g,5); break; }
        case 'D': { uint8_t g[5]={6,5,5,5,6}; memcpy(rows,g,5); break; }
        case 'E': { uint8_t g[5]={7,4,6,4,7}; memcpy(rows,g,5); break; }
        case 'F': { uint8_t g[5]={7,4,6,4,4}; memcpy(rows,g,5); break; }
        case 'G': { uint8_t g[5]={7,4,5,5,7}; memcpy(rows,g,5); break; }
        case 'H': { uint8_t g[5]={5,5,7,5,5}; memcpy(rows,g,5); break; }
        case 'I': { uint8_t g[5]={7,2,2,2,7}; memcpy(rows,g,5); break; }
        case 'J': { uint8_t g[5]={1,1,1,5,7}; memcpy(rows,g,5); break; }
        case 'K': { uint8_t g[5]={5,5,6,5,5}; memcpy(rows,g,5); break; }
        case 'L': { uint8_t g[5]={4,4,4,4,7}; memcpy(rows,g,5); break; }
        case 'M': { uint8_t g[5]={5,7,5,5,5}; memcpy(rows,g,5); break; }
        case 'N': { uint8_t g[5]={6,5,5,5,5}; memcpy(rows,g,5); break; }
        case 'O': { uint8_t g[5]={7,5,5,5,7}; memcpy(rows,g,5); break; }
        case 'P': { uint8_t g[5]={7,5,7,4,4}; memcpy(rows,g,5); break; }
        case 'Q': { uint8_t g[5]={7,5,5,7,3}; memcpy(rows,g,5); break; }
        case 'R': { uint8_t g[5]={6,5,6,5,5}; memcpy(rows,g,5); break; }
        case 'S': { uint8_t g[5]={7,4,7,1,7}; memcpy(rows,g,5); break; }
        case 'T': { uint8_t g[5]={7,2,2,2,2}; memcpy(rows,g,5); break; }
        case 'U': { uint8_t g[5]={5,5,5,5,7}; memcpy(rows,g,5); break; }
        case 'V': { uint8_t g[5]={5,5,5,5,2}; memcpy(rows,g,5); break; }
        case 'W': { uint8_t g[5]={5,5,5,7,5}; memcpy(rows,g,5); break; }
        case 'X': { uint8_t g[5]={5,5,2,5,5}; memcpy(rows,g,5); break; }
        case 'Y': { uint8_t g[5]={5,5,2,2,2}; memcpy(rows,g,5); break; }
        case 'Z': { uint8_t g[5]={7,1,2,4,7}; memcpy(rows,g,5); break; }
        case '0': { uint8_t g[5]={7,5,5,5,7}; memcpy(rows,g,5); break; }
        case '1': { uint8_t g[5]={2,6,2,2,7}; memcpy(rows,g,5); break; }
        case '2': { uint8_t g[5]={7,1,7,4,7}; memcpy(rows,g,5); break; }
        case '3': { uint8_t g[5]={7,1,7,1,7}; memcpy(rows,g,5); break; }
        case '4': { uint8_t g[5]={5,5,7,1,1}; memcpy(rows,g,5); break; }
        case '5': { uint8_t g[5]={7,4,7,1,7}; memcpy(rows,g,5); break; }
        case '6': { uint8_t g[5]={7,4,7,5,7}; memcpy(rows,g,5); break; }
        case '7': { uint8_t g[5]={7,1,1,2,2}; memcpy(rows,g,5); break; }
        case '8': { uint8_t g[5]={7,5,7,5,7}; memcpy(rows,g,5); break; }
        case '9': { uint8_t g[5]={7,5,7,1,7}; memcpy(rows,g,5); break; }
        case ':': { uint8_t g[5]={0,2,0,2,0}; memcpy(rows,g,5); break; }
        case '.': { uint8_t g[5]={0,0,0,0,2}; memcpy(rows,g,5); break; }
        case ',': { uint8_t g[5]={0,0,0,2,4}; memcpy(rows,g,5); break; }
        case '!': { uint8_t g[5]={2,2,2,0,2}; memcpy(rows,g,5); break; }
        case '?': { uint8_t g[5]={7,1,2,0,2}; memcpy(rows,g,5); break; }
        case '-': { uint8_t g[5]={0,0,7,0,0}; memcpy(rows,g,5); break; }
        case '_': { uint8_t g[5]={0,0,0,0,7}; memcpy(rows,g,5); break; }
        case '/': { uint8_t g[5]={1,1,2,4,4}; memcpy(rows,g,5); break; }
        case '(': { uint8_t g[5]={2,4,4,4,2}; memcpy(rows,g,5); break; }
        case ')': { uint8_t g[5]={2,1,1,1,2}; memcpy(rows,g,5); break; }
        case '\'': { uint8_t g[5]={2,2,0,0,0}; memcpy(rows,g,5); break; }
        case '+': { uint8_t g[5]={0,2,7,2,0}; memcpy(rows,g,5); break; }
        case '=': { uint8_t g[5]={0,7,0,7,0}; memcpy(rows,g,5); break; }
        case '%': { uint8_t g[5]={5,1,2,4,5}; memcpy(rows,g,5); break; }
        case '"': { uint8_t g[5]={5,5,0,0,0}; memcpy(rows,g,5); break; }
        case ';': { uint8_t g[5]={0,2,0,2,4}; memcpy(rows,g,5); break; }
        case '~': { uint8_t g[5]={0,7,0,0,0}; memcpy(rows,g,5); break; }
        default: break;
    }
}

uint32_t nextUtf8Codepoint(const string& txt, uint& idx) {
    uint8_t b0 = (uint8_t)txt[idx++];
    if(b0 < 0x80) return b0;
    if((b0 & 0xE0) == 0xC0 && idx < (uint)txt.size()) {
        uint8_t b1 = (uint8_t)txt[idx];
        if((b1 & 0xC0) == 0x80) { idx++; return ((uint32_t)(b0 & 0x1F) << 6) | (b1 & 0x3F); }
    } else if((b0 & 0xF0) == 0xE0 && idx + 1 < (uint)txt.size()) {
        uint8_t b1 = (uint8_t)txt[idx], b2 = (uint8_t)txt[idx + 1];
        if((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            idx += 2;
            return ((uint32_t)(b0 & 0x0F) << 12) | ((uint32_t)(b1 & 0x3F) << 6) | (b2 & 0x3F);
        }
    }
    return '?';
}

char foldPortugueseCodepoint(uint32_t cp, int& outAccent) {
    outAccent = 0;
    if(cp < 128) return (char)cp;
    switch(cp) {
        case 0x00C1: case 0x00E1: outAccent = 1; return 'A'; // Á á
        case 0x00C0: case 0x00E0: outAccent = 2; return 'A'; // À à
        case 0x00C2: case 0x00E2: outAccent = 3; return 'A'; // Â â
        case 0x00C3: case 0x00E3: outAccent = 4; return 'A'; // Ã ã
        case 0x00C4: case 0x00E4: outAccent = 4; return 'A'; // Ä ä
        case 0x00C9: case 0x00E9: outAccent = 1; return 'E'; // É é
        case 0x00C8: case 0x00E8: outAccent = 2; return 'E'; // È è
        case 0x00CA: case 0x00EA: outAccent = 3; return 'E'; // Ê ê
        case 0x00CB: case 0x00EB: outAccent = 4; return 'E'; // Ë ë
        case 0x00CD: case 0x00ED: outAccent = 1; return 'I'; // Í í
        case 0x00CC: case 0x00EC: outAccent = 2; return 'I'; // Ì ì
        case 0x00CE: case 0x00EE: outAccent = 3; return 'I'; // Î î
        case 0x00CF: case 0x00EF: outAccent = 4; return 'I'; // Ï ï
        case 0x00D3: case 0x00F3: outAccent = 1; return 'O'; // Ó ó
        case 0x00D2: case 0x00F2: outAccent = 2; return 'O'; // Ò ò
        case 0x00D4: case 0x00F4: outAccent = 3; return 'O'; // Ô ô
        case 0x00D5: case 0x00F5: outAccent = 4; return 'O'; // Õ õ
        case 0x00D6: case 0x00F6: outAccent = 4; return 'O'; // Ö ö
        case 0x00DA: case 0x00FA: outAccent = 1; return 'U'; // Ú ú
        case 0x00D9: case 0x00F9: outAccent = 2; return 'U'; // Ù ù
        case 0x00DB: case 0x00FB: outAccent = 3; return 'U'; // Û û
        case 0x00DC: case 0x00FC: outAccent = 4; return 'U'; // Ü ü
        case 0x00C7: case 0x00E7: outAccent = 5; return 'C'; // Ç ç
        case 0x00D1: case 0x00F1: outAccent = 4; return 'N'; // Ñ ñ
        default: return '?';
    }
}

void osdDrawText3x5(
    uint32_t* output, uint stride, uint width, uint height,
    uint x0, uint y0, uint32_t col, const string& txt, bool shadow = true
) {
    const uint charW = 4;
    const uint32_t alpha = (col >> 24) & 0xFFu;
    auto putPx = [&](uint px, uint py) {
        if(px >= width || py >= height) return;
        if(shadow && px + 1 < width && py + 1 < height) {
            if(alpha >= 255) {
                output[(py + 1) * stride + (px + 1)] = 0xFF000000u;
            } else {
                uint32_t sp = output[(py + 1) * stride + (px + 1)];
                uint32_t sr = ((sp >> 16) & 255) >> 1;
                uint32_t sg = ((sp >>  8) & 255) >> 1;
                uint32_t sb = ((sp >>  0) & 255) >> 1;
                output[(py + 1) * stride + (px + 1)] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
            }
        }
        if(alpha >= 255) {
            output[py * stride + px] = col;
        } else {
            const uint32_t bg = output[py * stride + px];
            const uint32_t inv = 255u - alpha;
            const uint32_t r = (((col >> 16) & 255u) * alpha + ((bg >> 16) & 255u) * inv) / 255u;
            const uint32_t g = (((col >>  8) & 255u) * alpha + ((bg >>  8) & 255u) * inv) / 255u;
            const uint32_t b = (((col >>  0) & 255u) * alpha + ((bg >>  0) & 255u) * inv) / 255u;
            output[py * stride + px] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    };
    uint idx = 0;
    uint colIdx = 0;
    while(idx < (uint)txt.size()) {
        const uint lx = x0 + colIdx * charW;
        if(lx + 3 >= width) break;
        const uint32_t cp = nextUtf8Codepoint(txt, idx);
        int accent = 0;
        const char baseCh = foldPortugueseCodepoint(cp, accent);
        uint8_t rows[5];
        osdGlyph3x5(baseCh, rows);
        for(uint ry = 0; ry < 5; ++ry) {
            for(uint rx = 0; rx < 3; ++rx) {
                if(rows[ry] & (4 >> rx)) putPx(lx + rx, y0 + ry);
            }
        }
        if(accent == 1 && y0 >= 1) { putPx(lx + 2, y0 - 1); }
        else if(accent == 2 && y0 >= 1) { putPx(lx, y0 - 1); }
        else if(accent == 3 && y0 >= 1) { putPx(lx + 1, y0 - 1); }
        else if(accent == 4 && y0 >= 1) { putPx(lx, y0 - 1); putPx(lx + 2, y0 - 1); }
        else if(accent == 5) { putPx(lx + 1, y0 + 5); }
        ++colIdx;
    }
}

} // namespace

auto Program::netplayDrawChat(uint32_t* output, uint pitchBytes, uint width, uint height) -> void {
    if(!output || width < 128 || height < 64) return;
    const uint64 nowMs = chrono::millisecond();

    bool anyRecent = false;
    for(auto& m : netplay.chat.messages) {
        if(nowMs - m.timeMs <= m.durationMs) {
            anyRecent = true;
            break;
        }
    }

    vector<string> lines;
    if(netplay.chat.typing) {
        for(auto& m : netplay.chat.messages) {
            lines.append(m.text);
        }
        lines.append(string{"Say: ", netplay.chat.input, "_"});
    } else if(anyRecent) {
        for(auto& m : netplay.chat.messages) {
            if(nowMs - m.timeMs <= m.durationMs) {
                lines.append(m.text);
            }
        }
        while(lines.size() > 6) {
            lines.removeLeft();
        }
    }
    if(lines.size() == 0) return;

    const uint lineH = 7;
    const uint charW = 4;
    const uint pad = 3;
    const uint boxH = (uint)lines.size() * lineH + pad * 2;
    uint maxCols = 0;
    for(auto& l : lines) maxCols = max(maxCols, (uint)l.size());
    const uint boxW = min(width - pad * 2, maxCols * charW + pad * 2);
    const uint bx0 = pad;
    const uint by0 = (height > boxH + pad) ? (height - boxH - pad) : 0;
    const uint stride = pitchBytes >> 2;

    // Semi-transparent backdrop (50% darken while typing, ~38% darken after sent)
    for(uint y = by0; y < min(height, by0 + boxH); ++y) {
        uint32_t* row = output + y * stride;
        for(uint x = bx0; x < min(width, bx0 + boxW); ++x) {
            uint32_t p = row[x];
            uint32_t r = netplay.chat.typing ? (((p >> 16) & 255) >> 1) : ((((p >> 16) & 255) * 5) >> 3);
            uint32_t g = netplay.chat.typing ? (((p >>  8) & 255) >> 1) : ((((p >>  8) & 255) * 5) >> 3);
            uint32_t b = netplay.chat.typing ? (((p >>  0) & 255) >> 1) : ((((p >>  0) & 255) * 5) >> 3);
            row[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }

    const string p1Name = netplayP1Name ? netplayP1Name : string{"PLAYER 1"};
    const string p2Name = netplayP2Name ? netplayP2Name : string{"PLAYER 2"};
    const string p1Prefix = {p1Name, ":"};
    const string p2Prefix = {p2Name, ":"};

    for(uint li = 0; li < (uint)lines.size(); ++li) {
        const string& txt = lines[li];
        const uint y = by0 + pad + li * lineH;
        const uint x0 = bx0 + pad;
        const uint maxX = bx0 + boxW;
        const bool isPrompt = netplay.chat.typing && (li + 1 == (uint)lines.size());
        if(isPrompt) {
            osdDrawText3x5(output, stride, maxX, height, x0, y, 0xFF38BDF8u, txt, true);
        } else if(txt.beginsWith("HOTKEYS:")) {
            osdDrawText3x5(output, stride, maxX, height, x0, y, 0xFFFBBF24u, txt, false);
        } else if(txt.beginsWith("Alt+Enter=") || txt.beginsWith("Backspace=") || txt.beginsWith("F2=")) {
            osdDrawText3x5(output, stride, maxX, height, x0, y, 0xFFF1F5F9u, txt, false);
        } else if(txt.beginsWith(p1Prefix)) {
            osdDrawText3x5(output, stride, maxX, height, x0, y, 0xD8FF3C3Cu, p1Name, false);
            osdDrawText3x5(output, stride, maxX, height, x0 + (uint)p1Name.size() * charW, y, 0xD8F1F5F9u, txt.slice(p1Name.size()), false);
        } else if(txt.beginsWith(p2Prefix)) {
            osdDrawText3x5(output, stride, maxX, height, x0, y, 0xD838BDF8u, p2Name, false);
            osdDrawText3x5(output, stride, maxX, height, x0 + (uint)p2Name.size() * charW, y, 0xD8F1F5F9u, txt.slice(p2Name.size()), false);
        } else {
            osdDrawText3x5(output, stride, maxX, height, x0, y, 0xD8F1F5F9u, txt, false);
        }
    }
}

auto Program::netplayDrawStats(uint32_t* output, uint pitchBytes, uint width, uint height) -> void {
    if(!output || width < 128 || height < 64) return;
    if(!netplay.stats.showStatsHud) return;
    const uint64 nowMs = chrono::millisecond();

    if(nowMs - netplay.stats.lastHudMs >= 500 || !netplay.stats.strPerf) {
        const double avgFt = (netplay.stats.ftCount > 0)
            ? (netplay.stats.ftSumMs / double(netplay.stats.ftCount))
            : 16.67;
        const double fps = (avgFt > 0.01) ? (1000.0 / avgFt) : 60.0;
        netplay.stats.ftSumMs = 0.0;
        netplay.stats.ftCount = 0;

        int pingMs = 0;
        int jitterMs = 0;
        for(auto& ns : netplay.netStats) {
            if(ns.avg_ping > 0.0f) {
                pingMs = (int)(ns.avg_ping + 0.5f);
                jitterMs = (int)(ns.jitter + 0.5f);
                break;
            }
        }

        char buf[64];
        snprintf(buf, sizeof(buf), "%.1f FPS", fps);
        netplay.stats.strPerf = buf;
        snprintf(buf, sizeof(buf), "%.2fms", avgFt);
        netplay.stats.strFt = buf;
        netplay.stats.strMode = netplayConnMode ? netplayConnMode : string{"P2P"};
        snprintf(buf, sizeof(buf), "%dms", pingMs);
        netplay.stats.strPing = buf;
        snprintf(buf, sizeof(buf), "J:%d", jitterMs);
        netplay.stats.strJitter = buf;
        snprintf(buf, sizeof(buf), "D:%u", (uint)netplayDelay);
        netplay.stats.strDelay = buf;
        snprintf(buf, sizeof(buf), "RA:%u", (uint)netplay.stats.activeRunAhead);
        netplay.stats.strRa = buf;
        snprintf(buf, sizeof(buf), "RB:%u", netplay.stats.rollbackFrames);
        netplay.stats.strRb = buf;
        netplay.stats.lastHudMs = nowMs;
    }

    const uint lineH = 7;
    const uint charW = 4;
    const uint padX = 4;
    const uint topPad = 1;
    const uint stride = pitchBytes >> 2;
    const uint32_t discreteCol = 0x88A7F3D0u; // ~53% opacity (matches players HUD)

    if(netplay.stats.hudMode == 0) {
        const string fullPing = {"Ping:", netplay.stats.strPing};
        const string* rows[5] = {
            &netplay.stats.strPerf,
            &netplay.stats.strMode,
            &fullPing,
            &netplay.stats.strDelay,
            &netplay.stats.strRa
        };
        for(uint i = 0; i < 5; ++i) {
            const uint w = (uint)rows[i]->size() * charW;
            const uint x = (width > w + padX) ? (width - w - padX) : 0;
            const uint y = topPad + i * lineH;
            osdDrawText3x5(output, stride, width, height, x, y, discreteCol, *rows[i], false);
        }
    } else {
        const string fullPing = {"Ping:", netplay.stats.strPing};
        const string* rows[7] = {
            &netplay.stats.strPerf,
            &netplay.stats.strMode,
            &fullPing,
            &netplay.stats.strJitter,
            &netplay.stats.strDelay,
            &netplay.stats.strRa,
            &netplay.stats.strRb
        };
        for(uint i = 0; i < 7; ++i) {
            const uint w = (uint)rows[i]->size() * charW;
            const uint x = (width > w + padX) ? (width - w - padX) : 0;
            const uint y = topPad + i * lineH;
            osdDrawText3x5(output, stride, width, height, x, y, discreteCol, *rows[i], false);
        }
    }
}

auto Program::netplayDrawDisconnectModal(uint32_t* output, uint pitchBytes, uint width, uint height) -> void {
    if(!output || width < 128 || height < 64) return;
    const uint stride = pitchBytes >> 2;

    // 1. Subtle fullscreen dim (50% darken)
    for(uint py = 0; py < height; ++py) {
        uint32_t* row = output + py * stride;
        for(uint px = 0; px < width; ++px) {
            row[px] = ((row[px] & 0xFEFEFEFEu) >> 1) | 0xFF000000u;
        }
    }

    auto fillRect = [&](uint rx, uint ry, uint rw, uint rh, uint32_t col) {
        const uint x1 = min(width, rx + rw);
        const uint y1 = min(height, ry + rh);
        for(uint py = ry; py < y1; ++py) {
            uint32_t* row = output + py * stride;
            for(uint px = rx; px < x1; ++px) {
                row[px] = col;
            }
        }
    };
    auto drawBorder = [&](uint rx, uint ry, uint rw, uint rh, uint32_t col) {
        if(rw < 2 || rh < 2) return;
        fillRect(rx, ry, rw, 1, col);
        fillRect(rx, ry + rh - 1, rw, 1, col);
        fillRect(rx, ry, 1, rh, col);
        fillRect(rx + rw - 1, ry, 1, rh, col);
    };

    const uint sc = 1;
    const uint boxW = min(width - 8, max(240u, width * 76 / 100));
    const uint boxH = min(height - 8, 86u);
    const uint boxX = (width - boxW) / 2;
    const uint boxY = (height - boxH) / 2;
    const uint hdrH = 20u;

    const bool isAppClosed = (netplay.disconnectReason == 1);
    const uint32_t colDlgBg   = 0xFF14181Eu;
    const uint32_t colHdrBg   = 0xFF0D1014u;
    const uint32_t colCardBg  = 0xFF1A2028u;
    const uint32_t colBorder  = 0xFF323E4Eu;
    const uint32_t colText    = 0xFFF3F4F6u;
    const uint32_t colSub     = 0xFF9CA3AFu;
    const uint32_t colStatus  = isAppClosed ? 0xFFF59E0Bu : 0xFFEF4444u;

    // 2. Dialog frame & header
    fillRect(boxX, boxY, boxW, boxH, colDlgBg);
    fillRect(boxX, boxY, boxW, hdrH, colHdrBg);
    fillRect(boxX, boxY + hdrH, boxW, 1, colBorder);
    drawBorder(boxX, boxY, boxW, boxH, colBorder);
    fillRect(boxX + 6, boxY + 4, 3, hdrH - 8, colStatus);

    const string hdrStr = isAppClosed
        ? "MATCH ENDED - OPPONENT CLOSED WINDOW"
        : "MATCH ENDED - CONNECTION LOST";
    const string rsnStr = isAppClosed
        ? "The other player closed the game."
        : "Connection to opponent was lost.";
    const string detStr = isAppClosed
        ? "Session terminated. Closing..."
        : "Network drop or opponent closed.";

    osdDrawText(output, stride, boxX + boxW - 4, height, boxX + 13, boxY + 6, sc, colText, hdrStr, false);

    // 3. Inner info card
    const uint cardX = boxX + 6;
    const uint cardY = boxY + hdrH + 6;
    const uint cardW = boxW - 12;
    const uint cardH = 38u;
    fillRect(cardX, cardY, cardW, cardH, colCardBg);
    drawBorder(cardX, cardY, cardW, cardH, colBorder);
    osdDrawText(output, stride, cardX + cardW - 4, height, cardX + 6, cardY + 7, sc, colText, rsnStr, false);
    osdDrawText(output, stride, cardX + cardW - 4, height, cardX + 6, cardY + 21, sc, colSub, detStr, false);

    // 4. Blinking countdown prompt
    const uint64 nowMs = chrono::millisecond();
    const uint64 elapsedMs = (nowMs >= netplay.disconnectTimeMs) ? (nowMs - netplay.disconnectTimeMs) : 0;
    const int remaining = max(0, 5 - (int)(elapsedMs / 1000));
    const bool blink = ((nowMs / 400) % 2) == 0;
    const uint32_t colPrompt = blink ? 0xFF68CAFBu : 0xFF3A6E88u;

    char pbuf[64];
    snprintf(pbuf, sizeof(pbuf), "Closing in %ds (ENTER / ESC)", remaining);
    string promptStr{pbuf};
    const uint pw = (uint)promptStr.size() * 6 * sc;
    const uint px = (boxW > pw) ? (boxX + (boxW - pw) / 2) : (boxX + 4);
    osdDrawText(output, stride, boxX + boxW - 4, height, px, boxY + boxH - 15, sc, colPrompt, promptStr, false);
}

auto Program::drawVolumeOsd(uint32_t* output, uint pitchBytes, uint width, uint height) -> void {
    if(!output || width < 140 || height < 48 || volumeOsdTimeMs == 0) return;
    const uint64 nowMs = chrono::millisecond();
    if(nowMs < volumeOsdTimeMs || (nowMs - volumeOsdTimeMs) > 2000) return;

    const uint stride = pitchBytes >> 2;
    const uint boxW = 128;
    const uint boxH = 17;
    const uint boxX = (width - boxW) / 2;
    const uint boxY = (netplay.mode == Netplay::Running) ? 20 : 8;

    // Darken backdrop (~75%) inside pill
    for(uint py = boxY; py < min(height, boxY + boxH); ++py) {
        uint32_t* row = output + py * stride;
        for(uint px = boxX; px < min(width, boxX + boxW); ++px) {
            uint32_t p = row[px];
            uint32_t r = ((p >> 16) & 255) >> 2;
            uint32_t g = ((p >>  8) & 255) >> 2;
            uint32_t b = ((p >>  0) & 255) >> 2;
            row[px] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }

    auto fillRect = [&](uint rx, uint ry, uint rw, uint rh, uint32_t col) {
        const uint x1 = min(width, rx + rw);
        const uint y1 = min(height, ry + rh);
        for(uint py = ry; py < y1; ++py) {
            uint32_t* row = output + py * stride;
            for(uint px = rx; px < x1; ++px) {
                row[px] = col;
            }
        }
    };

    // 1px border
    const uint32_t colBorder = 0xFF323E4Eu;
    fillRect(boxX, boxY, boxW, 1, colBorder);
    fillRect(boxX, boxY + boxH - 1, boxW, 1, colBorder);
    fillRect(boxX, boxY, 1, boxH, colBorder);
    fillRect(boxX + boxW - 1, boxY, 1, boxH, colBorder);

    // Label "VOL"
    osdDrawText3x5(output, stride, boxX + boxW - 2, height, boxX + 5, boxY + 6, 0xFFE2E8F0u, "VOL", true);

    // Intensity bar (0..200%, 100% tick at midpoint)
    const uint barX = boxX + 20;
    const uint barY = boxY + 6;
    const uint barW = 80;
    const uint barH = 5;
    fillRect(barX, barY, barW, barH, 0xFF1E293Bu);

    const uint vol = min(200u, (uint)settings.audio.volume);
    const uint fillW = (vol * barW) / 200u;
    const uint32_t fillCol = (vol == 0) ? 0xFF64748Bu : (vol <= 100 ? 0xFF22C55Eu : 0xFFF59E0Bu);
    if(fillW > 0) {
        fillRect(barX, barY, fillW, barH, fillCol);
    }
    // 100% midpoint tick
    fillRect(barX + barW / 2, barY - 1, 1, barH + 2, 0xFF94A3B8u);

    // Percentage text
    char vbuf[16];
    snprintf(vbuf, sizeof(vbuf), "%u%%", vol);
    osdDrawText3x5(output, stride, boxX + boxW - 2, height, boxX + 104, boxY + 6, 0xFFF1F5F9u, string{vbuf}, true);
}

auto Program::writeSpeedrunResult(bool saved) -> void {
    if(!speedrunResultPath) return;
    const uint64 ms = (uint64)((double)speedrunFrames * 1000.0 / 60.0988138974405);
    string content = {
        "ms=", ms, "\n",
        "frames=", speedrunFrames, "\n",
        "saved=", saved ? 1 : 0, "\n"
    };
    string tmpPath = {speedrunResultPath, ".tmp"};
    if(file::write(tmpPath, content)) {
        file::move(tmpPath, speedrunResultPath);
    } else {
        file::write(speedrunResultPath, content);
    }
}

auto Program::drawSpeedrunOsd(uint32_t* output, uint pitchBytes, uint width, uint height) -> void {
    if(!speedrunMode || netplay.mode == Netplay::Running || !output || width < 120 || height < 48) return;

    if(!speedrunStarted) {
        speedrunStarted = true;
        speedrunFrames = 0;
        speedrunPaused = false;
        speedrunSaved = false;
    }

#if defined(_WIN32)
    static bool srF8Was = false;
    static bool srF10Was = false;
    static bool srF11Was = false;
    DWORD fgPid = 0;
    const HWND fgHwnd = GetForegroundWindow();
    if(fgHwnd) GetWindowThreadProcessId(fgHwnd, &fgPid);
    const bool isFocused = (fgPid == GetCurrentProcessId());
    const bool f8Down  = isFocused && ((GetAsyncKeyState(VK_F8)  & 0x8000) != 0);
    const bool f10Down = isFocused && ((GetAsyncKeyState(VK_F10) & 0x8000) != 0);
    const bool f11Down = isFocused && ((GetAsyncKeyState(VK_F11) & 0x8000) != 0);
    if(f8Down && !srF8Was) {
        speedrunFrames = 0;
        speedrunPaused = false;
        speedrunSaved = false;
        writeSpeedrunResult(false);
    }
    if(f10Down && !srF10Was) {
        speedrunPaused = !speedrunPaused;
        writeSpeedrunResult(false);
    }
    if(f11Down && !srF11Was && speedrunFrames > 0) {
        speedrunPaused = true;
        speedrunSaved = true;
        writeSpeedrunResult(true);
    }
    srF8Was  = f8Down;
    srF10Was = f10Down;
    srF11Was = f11Down;
#endif

    if(!speedrunPaused) {
        speedrunFrames++;
        if((speedrunFrames % 60) == 0) {
            writeSpeedrunResult(false);
        }
    }

    const uint64 totalMs = (uint64)((double)speedrunFrames * 1000.0 / 60.0988138974405);
    const uint64 ms   = totalMs % 1000;
    const uint64 secs = (totalMs / 1000) % 60;
    const uint64 mins = (totalMs / 60000) % 60;
    const uint64 hrs  = totalMs / 3600000;

    char tbuf[32];
    if(hrs > 0) {
        snprintf(tbuf, sizeof(tbuf), "%02llu:%02llu:%02llu.%03llu",
            (unsigned long long)hrs, (unsigned long long)mins,
            (unsigned long long)secs, (unsigned long long)ms);
    } else {
        snprintf(tbuf, sizeof(tbuf), "%02llu:%02llu.%03llu",
            (unsigned long long)mins, (unsigned long long)secs,
            (unsigned long long)ms);
    }

    const char* badge = speedrunSaved ? "SAVED" : (speedrunPaused ? "PAUSE" : "RUN");
    const uint32_t borderCol = speedrunSaved ? 0xFF4ADE80u : (speedrunPaused ? 0xFFF59E0Bu : 0xFF22C55Eu);
    const uint32_t textCol   = speedrunSaved ? 0xFF86EFACu : (speedrunPaused ? 0xFFFDE68Au : 0xFFF1F5F9u);

    const uint stride = pitchBytes >> 2;
    const uint timeLen = (uint)strlen(tbuf);
    const uint badgeLen = (uint)strlen(badge);
    const uint boxW = max(68u, (timeLen * 4u) + (badgeLen * 4u) + 14u);
    const uint boxH = 13u;
    const uint boxX = (width > boxW + 6u) ? (width - boxW - 6u) : 2u;
    const uint boxY = 6u;

    // Dark translucent backdrop
    for(uint py = boxY; py < min(height, boxY + boxH); ++py) {
        uint32_t* row = output + py * stride;
        for(uint px = boxX; px < min(width, boxX + boxW); ++px) {
            uint32_t p = row[px];
            uint32_t r = ((p >> 16) & 255) >> 2;
            uint32_t g = ((p >>  8) & 255) >> 2;
            uint32_t b = ((p >>  0) & 255) >> 2;
            row[px] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }

    auto fillRect = [&](uint rx, uint ry, uint rw, uint rh, uint32_t col) {
        const uint x1 = min(width, rx + rw);
        const uint y1 = min(height, ry + rh);
        for(uint py = ry; py < y1; ++py) {
            uint32_t* row = output + py * stride;
            for(uint px = rx; px < x1; ++px) row[px] = col;
        }
    };

    fillRect(boxX, boxY, boxW, 1, borderCol);
    fillRect(boxX, boxY + boxH - 1, boxW, 1, borderCol);
    fillRect(boxX, boxY, 1, boxH, borderCol);
    fillRect(boxX + boxW - 1, boxY, 1, boxH, borderCol);

    osdDrawText3x5(output, stride, boxX + boxW - 2, height, boxX + 4, boxY + 4, borderCol, string{badge}, true);
    const uint tx = boxX + 4 + badgeLen * 4u + 5u;
    osdDrawText3x5(output, stride, boxX + boxW - 2, height, tx, boxY + 4, textCol, string{tbuf}, true);
}

auto Program::netplayDrawPlayers(uint32_t* output, uint pitchBytes, uint width, uint height) -> void {
    if(!output || width < 128 || height < 64) return;
    if(!netplay.stats.showPlayersHud) return;
    const uint stride = pitchBytes >> 2;
    const uint charW = 4;

    const string p1 = netplayP1Name ? netplayP1Name : string{"PLAYER 1"};
    const string p2 = netplayP2Name ? netplayP2Name : string{"PLAYER 2"};
    const string vs = "VS";

    const uint gap = 6;
    const uint w1 = (uint)p1.size() * charW;
    const uint wVs = (uint)vs.size() * charW;
    const uint w2 = (uint)p2.size() * charW;

    const uint cx = width / 2;
    const uint vsX = (cx > wVs / 2) ? (cx - wVs / 2) : 0;
    const uint p1X = (vsX > w1 + gap) ? (vsX - gap - w1) : 0;
    const uint p2X = vsX + wVs + gap;

    const uint halfSpan = max(cx - p1X, (p2X + w2) - cx);
    const uint padX = 5;
    const uint padY = 1;
    const uint barX0 = (cx > halfSpan + padX) ? (cx - halfSpan - padX) : 0;
    const uint barX1 = min(width, cx + halfSpan + padX);
    const uint barY0 = 0;
    const uint barY1 = min(height, barY0 + 5 + padY * 2);

    // Subtle translucent backdrop bar (~12.5% darken)
    for(uint py = barY0; py < barY1; ++py) {
        uint32_t* row = output + py * stride;
        for(uint px = barX0; px < barX1; ++px) {
            uint32_t p = row[px];
            uint32_t r = (((p >> 16) & 255) * 7) >> 3;
            uint32_t g = (((p >>  8) & 255) * 7) >> 3;
            uint32_t b = (((p >>  0) & 255) * 7) >> 3;
            row[px] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }

    const uint textY = barY0 + padY;
    osdDrawText3x5(output, stride, width, height, p1X, textY, 0x88FF3C3Cu, p1, false);   // P1 Crimson Red (~53% opacity)
    osdDrawText3x5(output, stride, width, height, vsX, textY, 0x8822C55Eu, vs, false);   // VS Green (~53% opacity)
    osdDrawText3x5(output, stride, width, height, p2X, textY, 0x8838BDF8u, p2, false);   // P2 Cyan (~53% opacity)
}

#ifdef _WIN32
namespace {
std::atomic<int> g_hudSpectatorCount{0};
}
#endif

auto Program::netplayDrawSpectators(uint32_t* output, uint pitchBytes, uint width, uint height) -> void {
#ifdef _WIN32
    if(!netplay.stats.showPlayersHud) return;
    const int cnt = g_hudSpectatorCount.load(std::memory_order_relaxed);
    if(cnt <= 0 || !output || width < 128 || height < 64) return;

    char buf[16];
    snprintf(buf, sizeof(buf), "%d", cnt);
    const string txt{buf};

    const uint iconW = 11;
    const uint iconH = 7;
    const uint gap = 3;
    const uint charW = 4;
    const uint padX = 5;
    const uint padY = 1;
    const uint textW = (uint)txt.size() * charW - 1;
    const uint boxW = padX * 2 + iconW + gap + textW;
    const uint boxH = padY * 2 + iconH;
    const uint bx0 = (width > boxW) ? ((width - boxW) / 2) : 0;
    const uint by0 = (height > boxH) ? (height - boxH) : 0;
    const uint stride = pitchBytes >> 2;

    // Subtle dark translucent pill backdrop (~38% darken)
    for(uint y = by0; y < min(height, by0 + boxH); ++y) {
        uint32_t* row = output + y * stride;
        for(uint x = bx0; x < min(width, bx0 + boxW); ++x) {
            uint32_t p = row[x];
            uint32_t r = (((p >> 16) & 255) * 5) >> 3;
            uint32_t g = (((p >>  8) & 255) * 5) >> 3;
            uint32_t b = (((p >>  0) & 255) * 5) >> 3;
            row[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }

    static const uint16_t eyeOutline[7] = {
        0x0F8, // ...*****...
        0x306, // .**.....**.
        0x401, // *.........*
        0x401, // *.........*
        0x401, // *.........*
        0x306, // .**.....**.
        0x0F8, // ...*****...
    };
    static const uint16_t eyePupil[7] = {
        0x000,
        0x000,
        0x070, // ....***....
        0x0D8, // ...**.**...
        0x070, // ....***....
        0x000,
        0x000,
    };

    const uint ix0 = bx0 + padX;
    const uint iy0 = by0 + padY;
    for(uint ry = 0; ry < iconH; ++ry) {
        const uint py = iy0 + ry;
        if(py >= height) continue;
        uint32_t* row = output + py * stride;
        for(uint rx = 0; rx < iconW; ++rx) {
            const uint16_t bit = (uint16_t)(1u << (iconW - 1 - rx));
            const uint px = ix0 + rx;
            if(px >= width) continue;
            if(eyeOutline[ry] & bit) {
                row[px] = 0xFFE2E8F0u;
            } else if(eyePupil[ry] & bit) {
                row[px] = 0xFF38BDF8u;
            }
        }
    }

    osdDrawText3x5(output, stride, width, height, ix0 + iconW + gap, iy0 + 1, 0xFFF1F5F9u, txt, true);
#endif
}

#ifdef _WIN32
namespace {

struct SpectateInputRec {
    uint32_t frame = 0;
    uint16_t p1 = 0;
    uint16_t p2 = 0;
};

static void spectateLog(const char*, ...) {}

static std::string spectateUrlEncode(const char* s) {
    std::string out;
    if(!s) return out;
    for(; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
            out.push_back((char)c);
        } else {
            char buf[4];
            snprintf(buf, sizeof(buf), "%%%02X", c);
            out.append(buf);
        }
    }
    return out;
}

static uint32_t spectateReadLe32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t spectateReadLe16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static void spectateWriteLe32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void spectateWriteLe16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

struct KeepAliveHttp {
    SOCKET sock = INVALID_SOCKET;

    void close() {
        if(sock != INVALID_SOCKET) {
            ::closesocket(sock);
            sock = INVALID_SOCKET;
        }
    }

    bool ensure(const std::string& host) {
        if(sock != INVALID_SOCKET) return true;
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        if(getaddrinfo(host.c_str(), "7078", &hints, &res) != 0 || !res) return false;
        SOCKET s = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if(s == INVALID_SOCKET) { freeaddrinfo(res); return false; }
        DWORD tv = 2500;
        ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
        ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
        int nodelay = 1;
        ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
        if(::connect(s, res->ai_addr, (int)res->ai_addrlen) != 0) {
            freeaddrinfo(res);
            ::closesocket(s);
            return false;
        }
        freeaddrinfo(res);
        sock = s;
        return true;
    }

    bool request(const std::string& host, const std::string& req, const uint8_t* body, size_t bodyLen, int& outStatus, std::vector<uint8_t>& outBody) {
        outStatus = 0;
        outBody.clear();
        for(int attempt = 0; attempt < 2; ++attempt) {
            if(!ensure(host)) return false;
            size_t rsent = 0;
            bool ok = true;
            while(rsent < req.size()) {
                int n = ::send(sock, req.data() + rsent, (int)(req.size() - rsent), 0);
                if(n <= 0) { ok = false; break; }
                rsent += (size_t)n;
            }
            if(ok && body && bodyLen > 0) {
                size_t sent = 0;
                while(sent < bodyLen) {
                    int n = ::send(sock, (const char*)(body + sent), (int)(bodyLen - sent), 0);
                    if(n <= 0) { ok = false; break; }
                    sent += (size_t)n;
                }
            }
            if(!ok) { close(); continue; }

            std::string raw;
            char buf[8192];
            size_t hdrEnd = std::string::npos;
            size_t clen = 0;
            for(;;) {
                int n = ::recv(sock, buf, (int)sizeof(buf), 0);
                if(n <= 0) { ok = false; break; }
                raw.append(buf, (size_t)n);
                if(hdrEnd == std::string::npos) {
                    size_t pos = raw.find("\r\n\r\n");
                    if(pos != std::string::npos) {
                        hdrEnd = pos + 4;
                        size_t sp1 = raw.find(' ');
                        if(sp1 == std::string::npos || sp1 >= pos) { ok = false; break; }
                        outStatus = atoi(raw.c_str() + sp1 + 1);
                        size_t clPos = raw.find("Content-Length:");
                        if(clPos == std::string::npos) clPos = raw.find("content-length:");
                        if(clPos != std::string::npos && clPos < pos) {
                            clen = (size_t)strtoull(raw.c_str() + clPos + 15, nullptr, 10);
                        }
                    }
                }
                if(hdrEnd != std::string::npos && raw.size() >= hdrEnd + clen) {
                    break;
                }
            }
            if(ok && hdrEnd != std::string::npos) {
                if(clen > 0) {
                    outBody.assign((const uint8_t*)raw.data() + hdrEnd, (const uint8_t*)raw.data() + hdrEnd + clen);
                }
                return true;
            }
            close();
        }
        return false;
    }
};

struct SpectateStreamer {
    std::atomic<bool> running{false};
    std::atomic<int> spectators{0};
    std::atomic<bool> wantState{false};
    std::mutex mtx;
    std::condition_variable cv;
    std::thread worker;
    std::string serverHost;
    std::string p1Encoded;

    // Host frame ring & pending state (guarded by mtx)
    static constexpr size_t RingSize = 128;
    SpectateInputRec ring[RingSize] = {};
    int64_t latestFrame = -1;
    int64_t nextFlushFrame = 0;
    int64_t pendingStateFrame = -1;
    std::vector<uint8_t> pendingStateRaw;
    bool hasReadyState = false;
    int64_t readyStateFrame = 0;
    std::vector<uint8_t> readyStateRaw;
    std::vector<SpectateInputRec> confirmedInputs;

    static void parseStatusJson(const std::vector<uint8_t>& body, int& outSpec, bool& outWant) {
        std::string resp((const char*)body.data(), body.size());
        size_t pos = resp.find("\"spectators\"");
        if(pos != std::string::npos) {
            pos = resp.find(':', pos);
            if(pos != std::string::npos) outSpec = atoi(resp.c_str() + pos + 1);
        }
        size_t wpos = resp.find("\"want_state\"");
        if(wpos != std::string::npos) {
            outWant = (resp.find("true", wpos) != std::string::npos);
        }
    }

    void threadMain() {
        KeepAliveHttp http;
        std::vector<uint8_t> respBody;
        std::vector<uint8_t> stateCopy;
        std::vector<SpectateInputRec> inpCopy;
        std::vector<uint8_t> payload;

        while(running.load()) {
            if(spectators.load() <= 0) {
                std::string req = "GET /api/spectate/status?p1=" + p1Encoded + " HTTP/1.1\r\nHost: " + serverHost + "\r\nConnection: keep-alive\r\n\r\n";
                int st = 0;
                if(http.request(serverHost, req, nullptr, 0, st, respBody) && st == 200) {
                    int cnt = -1;
                    bool want = false;
                    SpectateStreamer::parseStatusJson(respBody, cnt, want);
                    if(cnt >= 0) {
                        spectators.store(cnt);
                        g_hudSpectatorCount.store(cnt, std::memory_order_relaxed);
                    }
                    if(want) wantState.store(true);
                }
                std::unique_lock<std::mutex> lk(mtx);
                cv.wait_for(lk, std::chrono::milliseconds(spectators.load() > 0 ? 10 : 750), [&] { return !running.load(); });
                continue;
            }

            bool sendState = false;
            int64_t stFrame = 0;
            {
                std::unique_lock<std::mutex> lk(mtx);
                cv.wait_for(lk, std::chrono::milliseconds(45), [&] {
                    return !running.load() || hasReadyState || !confirmedInputs.empty();
                });
                if(!running.load()) break;
                if(hasReadyState) {
                    sendState = true;
                    stFrame = readyStateFrame;
                    stateCopy.swap(readyStateRaw);
                    hasReadyState = false;
                }
                if(!confirmedInputs.empty()) {
                    inpCopy.swap(confirmedInputs);
                }
            }

            if(sendState && !stateCopy.empty()) {
                uLongf srcLen = (uLongf)stateCopy.size();
                uLongf dstLen = compressBound(srcLen);
                payload.resize(4 + dstLen);
                spectateWriteLe32(payload.data(), (uint32_t)srcLen);
                if(compress2(payload.data() + 4, &dstLen, stateCopy.data(), srcLen, Z_BEST_SPEED) == Z_OK) {
                    size_t totalLen = 4 + (size_t)dstLen;
                    std::string path = "/api/spectate/state?p1=" + p1Encoded + "&frame=" + std::to_string(stFrame);
                    std::string req = "POST " + path + " HTTP/1.1\r\nHost: " + serverHost + "\r\nContent-Type: application/octet-stream\r\nContent-Length: " + std::to_string(totalLen) + "\r\nConnection: keep-alive\r\n\r\n";
                    int st = 0;
                    if(http.request(serverHost, req, payload.data(), totalLen, st, respBody) && st == 200) {
                        int cnt = -1;
                        bool want = false;
                        SpectateStreamer::parseStatusJson(respBody, cnt, want);
                        if(cnt >= 0) {
                            spectators.store(cnt);
                            g_hudSpectatorCount.store(cnt, std::memory_order_relaxed);
                        }
                    }
                }
                stateCopy.clear();
            }

            if(!inpCopy.empty()) {
                payload.resize(inpCopy.size() * 8);
                for(size_t i = 0; i < inpCopy.size(); ++i) {
                    spectateWriteLe32(payload.data() + i * 8 + 0, inpCopy[i].frame);
                    spectateWriteLe16(payload.data() + i * 8 + 4, inpCopy[i].p1);
                    spectateWriteLe16(payload.data() + i * 8 + 6, inpCopy[i].p2);
                }
                std::string path = "/api/spectate/inputs?p1=" + p1Encoded;
                std::string req = "POST " + path + " HTTP/1.1\r\nHost: " + serverHost + "\r\nContent-Type: application/octet-stream\r\nContent-Length: " + std::to_string(payload.size()) + "\r\nConnection: keep-alive\r\n\r\n";
                int st = 0;
                if(http.request(serverHost, req, payload.data(), payload.size(), st, respBody) && st == 200) {
                    int cnt = -1;
                    bool want = false;
                    SpectateStreamer::parseStatusJson(respBody, cnt, want);
                    if(cnt >= 0) {
                        spectators.store(cnt);
                        g_hudSpectatorCount.store(cnt, std::memory_order_relaxed);
                    }
                    if(want) wantState.store(true);
                }
                inpCopy.clear();
            }
        }
        http.close();
    }
};
SpectateStreamer g_spectateStreamer;

struct SpectateReceiver {
    std::atomic<bool> running{false};
    std::atomic<bool> streamEnded{false};
    std::mutex mtx;
    std::thread worker;
    std::string serverHost;
    std::string p1Encoded;
    std::string viewerEncoded;

    bool hasPendingState = false;
    uint32_t pendingStateFrame = 0;
    std::vector<uint8_t> pendingStateRaw;
    std::deque<SpectateInputRec> inputQueue;

    // Main-thread playback state
    bool synced = false;
    bool bufferingDone = false;
    uint32_t currentFrame = 0;
    uint64 emptySinceMs = 0;

    void threadMain() {
        KeepAliveHttp http;
        std::vector<uint8_t> body;
        int64_t since = -1;
        bool gotInitialState = false;

        while(running.load()) {
            if(!gotInitialState) {
                std::string path = "/api/spectate/state?p1=" + p1Encoded + "&viewer=" + viewerEncoded;
                std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + serverHost + "\r\nConnection: keep-alive\r\n\r\n";
                int st = 0;
                bool ok = http.request(serverHost, req, nullptr, 0, st, body);
                spectateLog("GET state ok=%d st=%d body=%zu", (int)ok, st, body.size());
                if(ok && st == 200 && body.size() > 8) {
                    uint32_t sframe = spectateReadLe32(body.data());
                    uint32_t rawLen = spectateReadLe32(body.data() + 4);
                    spectateLog("state sframe=%u rawLen=%u", sframe, rawLen);
                    if(rawLen > 0 && rawLen <= 8 * 1024 * 1024) {
                        std::vector<uint8_t> raw(rawLen);
                        uLongf outLen = (uLongf)rawLen;
                        int zrc = uncompress(raw.data(), &outLen, body.data() + 8, (uLong)(body.size() - 8));
                        spectateLog("uncompress rc=%d outLen=%lu", zrc, (unsigned long)outLen);
                        if(zrc == Z_OK && outLen == rawLen) {
                            {
                                std::lock_guard<std::mutex> lk(mtx);
                                pendingStateFrame = sframe;
                                pendingStateRaw.swap(raw);
                                hasPendingState = true;
                                inputQueue.clear();
                            }
                            since = (int64_t)sframe - 1;
                            gotInitialState = true;
                            continue;
                        }
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }

            std::string path = "/api/spectate/inputs?p1=" + p1Encoded + "&viewer=" + viewerEncoded + "&since=" + std::to_string(since);
            std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + serverHost + "\r\nConnection: keep-alive\r\n\r\n";
            int st = 0;
            bool iok = http.request(serverHost, req, nullptr, 0, st, body);
            static uint32_t inpLog = 0;
            if(!iok || st != 204 || (inpLog++ % 60) == 0) {
                spectateLog("GET inputs ok=%d st=%d body=%zu since=%lld", (int)iok, st, body.size(), (long long)since);
            }
            if(!iok) {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                continue;
            }
            if(st == 200 && (body.size() % 8) == 0 && !body.empty()) {
                std::lock_guard<std::mutex> lk(mtx);
                for(size_t off = 0; off < body.size(); off += 8) {
                    SpectateInputRec rec;
                    rec.frame = spectateReadLe32(body.data() + off + 0);
                    rec.p1 = spectateReadLe16(body.data() + off + 4);
                    rec.p2 = spectateReadLe16(body.data() + off + 6);
                    if((int64_t)rec.frame > since) {
                        inputQueue.push_back(rec);
                        since = (int64_t)rec.frame;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            } else if(st == 204) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            } else if(st == 404) {
                streamEnded.store(true);
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
        }
        http.close();
    }
};
SpectateReceiver g_spectateReceiver;

struct SpectateWatcher {
    std::atomic<bool> running{false};
    std::mutex mtx;
    std::condition_variable cv;
    std::thread worker;
    std::string serverHost;
    std::string p1Encoded;

    void threadMain() {
        KeepAliveHttp http;
        std::vector<uint8_t> respBody;
        while(running.load()) {
            std::string req = "GET /api/spectate/status?p1=" + p1Encoded + " HTTP/1.1\r\nHost: " + serverHost + "\r\nConnection: keep-alive\r\n\r\n";
            int st = 0;
            if(http.request(serverHost, req, nullptr, 0, st, respBody) && st == 200) {
                int cnt = -1;
                bool want = false;
                SpectateStreamer::parseStatusJson(respBody, cnt, want);
                if(cnt >= 0) g_hudSpectatorCount.store(cnt, std::memory_order_relaxed);
            }
            std::unique_lock<std::mutex> lk(mtx);
            cv.wait_for(lk, std::chrono::milliseconds(1500), [&] { return !running.load(); });
        }
        http.close();
    }
};
SpectateWatcher g_spectateWatcher;

} // namespace

auto spectateWatcherStart(const string& host, const string& p1Name) -> void {
    g_spectateWatcher.running.store(false);
    g_spectateWatcher.cv.notify_all();
    if(g_spectateWatcher.worker.joinable()) g_spectateWatcher.worker.join();
    g_hudSpectatorCount.store(0, std::memory_order_relaxed);
    g_spectateWatcher.serverHost = (const char*)host;
    g_spectateWatcher.p1Encoded = spectateUrlEncode((const char*)p1Name);
    g_spectateWatcher.running.store(true);
    g_spectateWatcher.worker = std::thread([] { g_spectateWatcher.threadMain(); });
}

auto spectateWatcherStop() -> void {
    g_spectateWatcher.running.store(false);
    g_spectateWatcher.cv.notify_all();
    if(g_spectateWatcher.worker.joinable()) g_spectateWatcher.worker.join();
    g_hudSpectatorCount.store(0, std::memory_order_relaxed);
}

auto spectateStreamerStart(const string& host, const string& p1Name) -> void {
    g_spectateStreamer.running.store(false);
    g_spectateStreamer.cv.notify_all();
    if(g_spectateStreamer.worker.joinable()) g_spectateStreamer.worker.join();
    g_hudSpectatorCount.store(0, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_spectateStreamer.mtx);
        g_spectateStreamer.serverHost = (const char*)host;
        g_spectateStreamer.p1Encoded = spectateUrlEncode((const char*)p1Name);
        g_spectateStreamer.spectators.store(0);
        g_spectateStreamer.wantState.store(false);
        g_spectateStreamer.latestFrame = -1;
        g_spectateStreamer.nextFlushFrame = 0;
        g_spectateStreamer.pendingStateFrame = -1;
        g_spectateStreamer.pendingStateRaw.clear();
        g_spectateStreamer.hasReadyState = false;
        g_spectateStreamer.readyStateRaw.clear();
        g_spectateStreamer.confirmedInputs.clear();
        for(auto& r : g_spectateStreamer.ring) r = {};
    }
    g_spectateStreamer.running.store(true);
    g_spectateStreamer.worker = std::thread([] { g_spectateStreamer.threadMain(); });
}

auto spectateStreamerStop() -> void {
    g_spectateStreamer.running.store(false);
    g_spectateStreamer.cv.notify_all();
    if(g_spectateStreamer.worker.joinable()) g_spectateStreamer.worker.join();
    g_hudSpectatorCount.store(0, std::memory_order_relaxed);
}

auto spectateReceiverStop() -> void {
    g_spectateReceiver.running.store(false);
    if(g_spectateReceiver.worker.joinable()) g_spectateReceiver.worker.join();
}

auto spectateHostBeforeRun(uint32_t frame, uint16_t b1, uint16_t b2, bool rollingBack) -> void {
    if(!g_spectateStreamer.running.load() || g_spectateStreamer.spectators.load() <= 0) return;

    std::vector<uint8_t> capturedState;
    bool needCapture = g_spectateStreamer.wantState.load() && !rollingBack;
    if(needCapture) {
        std::lock_guard<std::mutex> lk(g_spectateStreamer.mtx);
        if(g_spectateStreamer.pendingStateFrame >= 0 || g_spectateStreamer.hasReadyState) {
            needCapture = false;
        }
    }
    if(needCapture) {
        auto ser = emulator->serialize(1);
        if(ser.size() > 0) {
            capturedState.assign(ser.data(), ser.data() + ser.size());
        }
    }

    std::lock_guard<std::mutex> lk(g_spectateStreamer.mtx);
    if(rollingBack && g_spectateStreamer.pendingStateFrame >= 0 && (int64_t)frame <= g_spectateStreamer.pendingStateFrame) {
        g_spectateStreamer.pendingStateFrame = -1;
        g_spectateStreamer.pendingStateRaw.clear();
    }
    if(!capturedState.empty() && g_spectateStreamer.pendingStateFrame < 0) {
        g_spectateStreamer.pendingStateFrame = (int64_t)frame;
        g_spectateStreamer.pendingStateRaw.swap(capturedState);
    }

    SpectateInputRec& slot = g_spectateStreamer.ring[frame % SpectateStreamer::RingSize];
    slot.frame = frame;
    slot.p1 = b1;
    slot.p2 = b2;
    if((int64_t)frame > g_spectateStreamer.latestFrame) {
        g_spectateStreamer.latestFrame = (int64_t)frame;
    }

    const int64_t confirmCutoff = g_spectateStreamer.latestFrame - 10;
    if(g_spectateStreamer.nextFlushFrame < confirmCutoff - 64) {
        g_spectateStreamer.nextFlushFrame = confirmCutoff - 64;
        if(g_spectateStreamer.nextFlushFrame < 0) g_spectateStreamer.nextFlushFrame = 0;
    }
    while(g_spectateStreamer.nextFlushFrame <= confirmCutoff) {
        const SpectateInputRec& r = g_spectateStreamer.ring[g_spectateStreamer.nextFlushFrame % SpectateStreamer::RingSize];
        if((int64_t)r.frame == g_spectateStreamer.nextFlushFrame) {
            g_spectateStreamer.confirmedInputs.push_back(r);
        }
        g_spectateStreamer.nextFlushFrame++;
    }

    if(g_spectateStreamer.pendingStateFrame >= 0 && g_spectateStreamer.latestFrame >= g_spectateStreamer.pendingStateFrame + 10) {
        g_spectateStreamer.readyStateFrame = g_spectateStreamer.pendingStateFrame;
        g_spectateStreamer.readyStateRaw.swap(g_spectateStreamer.pendingStateRaw);
        g_spectateStreamer.hasReadyState = true;
        g_spectateStreamer.pendingStateFrame = -1;
        g_spectateStreamer.wantState.store(false);
    }

    if(g_spectateStreamer.hasReadyState || g_spectateStreamer.confirmedInputs.size() >= 2) {
        g_spectateStreamer.cv.notify_one();
    }
}

auto spectateRunFrame(Program& prog) -> void {
    std::vector<uint8_t> stateToLoad;
    uint32_t stateFrame = 0;
    {
        std::lock_guard<std::mutex> lk(g_spectateReceiver.mtx);
        if(g_spectateReceiver.hasPendingState) {
            g_spectateReceiver.hasPendingState = false;
            stateFrame = g_spectateReceiver.pendingStateFrame;
            stateToLoad.swap(g_spectateReceiver.pendingStateRaw);
        }
    }
    if(!stateToLoad.empty()) {
        const uint expectedSize = emulator->serialize(1).size();
        spectateLog("loading state frame=%u size=%zu expected=%u", stateFrame, stateToLoad.size(), expectedSize);
        if(stateToLoad.size() != expectedSize) {
            prog.showMessage("Spectate error: ROM state size mismatch");
            prog.netplay.disconnected = true;
            prog.netplay.disconnectReason = 2;
            prog.netplay.disconnectTimeMs = chrono::millisecond();
            return;
        }
        serializer s(stateToLoad.data(), stateToLoad.size());
        if(!emulator->unserialize(s)) {
            spectateLog("unserialize FAILED");
            prog.showMessage("Spectate error: failed to load state");
            prog.netplay.disconnected = true;
            prog.netplay.disconnectReason = 2;
            prog.netplay.disconnectTimeMs = chrono::millisecond();
            return;
        }
        spectateLog("unserialize done");
        g_spectateReceiver.synced = true;
        g_spectateReceiver.bufferingDone = false;
        g_spectateReceiver.currentFrame = stateFrame;
        if(prog.netplay.inputs.size() < 2) return;
    g_spectateReceiver.emptySinceMs = 0;
        {
            std::lock_guard<std::mutex> lk(g_spectateReceiver.mtx);
            while(!g_spectateReceiver.inputQueue.empty() && g_spectateReceiver.inputQueue.front().frame < stateFrame) {
                g_spectateReceiver.inputQueue.pop_front();
            }
        }
        prog.showMessage("Live Spectate: Synced!");
    }

    if(!g_spectateReceiver.synced) {
        audio.clear();
        prog.viewportRefresh();
        usleep(16 * 1000);
        return;
    }

    std::vector<SpectateInputRec> toRun;
    {
        std::lock_guard<std::mutex> lk(g_spectateReceiver.mtx);
        if(!g_spectateReceiver.bufferingDone) {
            if(g_spectateReceiver.inputQueue.size() < 18) {
                audio.clear();
                prog.viewportRefresh();
                usleep(16 * 1000);
                return;
            }
            g_spectateReceiver.bufferingDone = true;
        }
        int steps = (g_spectateReceiver.inputQueue.size() > 45) ? 2 : 1;
        while(steps-- > 0 && !g_spectateReceiver.inputQueue.empty()) {
            toRun.push_back(g_spectateReceiver.inputQueue.front());
            g_spectateReceiver.inputQueue.pop_front();
        }
    }

    if(toRun.empty()) {
        const uint64 nowMs = chrono::millisecond();
        if(g_spectateReceiver.emptySinceMs == 0) g_spectateReceiver.emptySinceMs = nowMs;
        if(g_spectateReceiver.streamEnded.load() && (nowMs - g_spectateReceiver.emptySinceMs) > 2000) {
            prog.showMessage("Match Ended - Stream Closed");
            prog.netplay.disconnected = true;
            prog.netplay.disconnectReason = 2;
            prog.netplay.disconnectTimeMs = nowMs;
            return;
        }
        if((nowMs - g_spectateReceiver.emptySinceMs) > 250) {
            g_spectateReceiver.bufferingDone = false;
            audio.clear();
            prog.viewportRefresh();
            usleep(16 * 1000);
        } else {
            usleep(2 * 1000);
        }
        return;
    }

    if(prog.netplay.inputs.size() < 2) return;
    g_spectateReceiver.emptySinceMs = 0;
    prog.mute &= ~Program::Mute::Always;
    emulator->setRunAhead(false);
    for(const auto& rec : toRun) {
        prog.netplay.inputs[0].u.value = (int16)rec.p1;
        prog.netplay.inputs[1].u.value = (int16)rec.p2;
        if(prog.netplay.inputs[0].u.btn.reset || prog.netplay.inputs[1].u.btn.reset) {
            emulator->reset();
        }
        emulator->run();
        g_spectateReceiver.currentFrame = rec.frame + 1;
    }
    static uint32_t runLogCnt = 0;
    if((runLogCnt++ % 120) == 0) {
        spectateLog("ran frame=%u q=%zu", g_spectateReceiver.currentFrame, toRun.size());
    }
}

static LONG WINAPI spectateCrashFilter(EXCEPTION_POINTERS* ep) {
    if(ep && ep->ExceptionRecord) {
        uintptr_t base = (uintptr_t)GetModuleHandleA(nullptr);
        uintptr_t addr = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
        spectateLog("CRASH code=0x%08lX addr=0x%p base=0x%p offset=0x%llX",
            (unsigned long)ep->ExceptionRecord->ExceptionCode,
            (void*)addr, (void*)base, (unsigned long long)(addr - base));
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void spectateSignalHandler(int sig) {
    spectateLog("SIGNAL %d", sig);
    _exit(128 + sig);
}

static void spectateTerminateHandler() {
    spectateLog("STD_TERMINATE");
    _exit(134);
}

auto Program::offlineReplayRecordStart() -> void {
    g_replayRecorder.stop();
    g_offlineReplayRecording = false;
    g_offlineReplayButtons[0] = 0;
    g_offlineReplayButtons[1] = 0;
    if(!replayRecordPath || !emulator->loaded()) return;

    emulator->connect(0, Netplay::Device::Gamepad);
    emulator->connect(1, Netplay::Device::Gamepad);
    netplayApplyDeterministicSettings();
    emulator->power();

    const serializer portableInit = emulator->serialize(1);
    if(portableInit.size() == 0) return;

    const string rGame = emulator->title() ? emulator->title() : string{"SNES"};
    const string rP1 = netplayP1Name ? netplayP1Name : string{"Player"};
    const string rP2 = netplayP2Name ? netplayP2Name : (speedrunMode ? string{"Speedrun"} : string{"Offline"});
    g_replayRecorder.start(replayRecordPath, rGame, rP1, rP2, portableInit);
    g_offlineReplayRecording = (g_replayRecorder.fp != nullptr);
}

auto Program::offlineReplayRecordStop() -> void {
    if(g_offlineReplayRecording) {
        g_replayRecorder.stop();
        g_offlineReplayRecording = false;
    }
    g_offlineReplayButtons[0] = 0;
    g_offlineReplayButtons[1] = 0;
}

auto Program::offlineReplayCaptureInput(uint port, uint button, int16 value) -> void {
    if(!g_offlineReplayRecording || port > 1) return;
    Netplay::Buttons b{};
    b.u.value = (int16)g_offlineReplayButtons[port];
    const uint16_t bit = value ? 1 : 0;
    switch(button) {
        case Netplay::SnesButton::B: b.u.btn.b = bit; break;
        case Netplay::SnesButton::Y: b.u.btn.y = bit; break;
        case Netplay::SnesButton::Select: b.u.btn.select = bit; break;
        case Netplay::SnesButton::Start: b.u.btn.start = bit; break;
        case Netplay::SnesButton::Up: b.u.btn.up = bit; break;
        case Netplay::SnesButton::Down: b.u.btn.down = bit; break;
        case Netplay::SnesButton::Left: b.u.btn.left = bit; break;
        case Netplay::SnesButton::Right: b.u.btn.right = bit; break;
        case Netplay::SnesButton::A: b.u.btn.a = bit; break;
        case Netplay::SnesButton::X: b.u.btn.x = bit; break;
        case Netplay::SnesButton::L: b.u.btn.l = bit; break;
        case Netplay::SnesButton::R: b.u.btn.r = bit; break;
        default: break;
    }
    g_offlineReplayButtons[port] = (uint16_t)b.u.value;
}

auto Program::offlineReplayRecordFrame() -> void {
    if(!g_offlineReplayRecording) return;
    g_replayRecorder.recordFrame(g_offlineReplayButtons[0], g_offlineReplayButtons[1]);
    g_offlineReplayButtons[0] = 0;
    g_offlineReplayButtons[1] = 0;
}

auto Program::netplayReplayPlayStart() -> void {
    g_replayPlayer.stop();
    string rpath = replayPlayPath;
    rpath.trim("\"", "\"");
    if(!rpath) return;
    FILE* fp = nullptr;
#ifdef _WIN32
    {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, (const char*)rpath, -1, nullptr, 0);
        if (wlen > 1) {
            std::wstring wpath(wlen - 1, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, (const char*)rpath, -1, wpath.data(), wlen);
            fp = _wfopen(wpath.c_str(), L"rb");
        }
    }
    if(!fp) fp = fopen((const char*)rpath, "rb");
#else
    fp = fopen((const char*)rpath, "rb");
#endif
    if(!fp) {
        MessageDialog({"Replay error: cannot open file:\n", rpath}).error();
        showMessage("Replay error: cannot open file");
        return;
    }
    char magic[8] = {};
    if(fread(magic, 1, 8, fp) != 8 || memcmp(magic, "SBREP1\0\0", 8) != 0) {
        fclose(fp);
        MessageDialog("Replay error: invalid file format.").error();
        showMessage("Replay error: invalid format");
        return;
    }
    uint32_t hlen = 0;
    if(fread(&hlen, 4, 1, fp) != 1 || hlen > 65536) {
        fclose(fp);
        MessageDialog("Replay error: corrupt header.").error();
        showMessage("Replay error: corrupt header");
        return;
    }
    if(hlen > 0) {
        std::vector<char> hbuf(hlen + 1, 0);
        if(fread(hbuf.data(), 1, hlen, fp) != hlen) {
            fclose(fp);
            MessageDialog("Replay error: truncated header.").error();
            return;
        }
        auto extractJsonStr = [](const char* json, const char* key) -> string {
            string needle = {"\"", key, "\":\""};
            const char* p = strstr(json, (const char*)needle);
            if(!p) return {};
            p += needle.size();
            string out;
            while(*p && *p != '"') {
                if(*p == '\\' && p[1]) ++p;
                out.append(*p++);
            }
            return out;
        };
        if(auto p1 = extractJsonStr(hbuf.data(), "p1")) netplayP1Name = p1;
        if(auto p2 = extractJsonStr(hbuf.data(), "p2")) netplayP2Name = p2;
    }
    uint32_t slen = 0;
    if(fread(&slen, 4, 1, fp) != 1 || slen == 0 || slen > 8 * 1024 * 1024) {
        fclose(fp);
        MessageDialog("Replay error: corrupt initial state.").error();
        showMessage("Replay error: corrupt state");
        return;
    }
    std::vector<uint8_t> sbuf(slen);
    if(fread(sbuf.data(), 1, slen, fp) != slen) {
        fclose(fp);
        MessageDialog("Replay error: truncated initial state.").error();
        return;
    }

    netplay.counter = 0;
    netplay.disconnected = false;
    netplay.inputs.reset();
    netplay.inputs.append(Netplay::Buttons());
    netplay.inputs.append(Netplay::Buttons());
    emulator->setRunAhead(false);
    emulator->connect(0, Netplay::Device::Gamepad);
    emulator->connect(1, Netplay::Device::Gamepad);
    netplayApplyDeterministicSettings();
    emulator->power();

    // Check bsnes serializer header (signature at 0, synchronize flag at offset 536).
    // Legacy replays recorded with serialize(0) contain raw libco coroutine stacks
    // from the recording process and crash if unserialized in a new process.
    // Because replays always begin right after emulator->power() with deterministic
    // settings, skipping unserialize for legacy (synchronize==0) states starts cleanly
    // at frame 0 without crashing.
    const bool hasValidSig = sbuf.size() >= 538
        && sbuf[0] == 0x42 && sbuf[1] == 0x53 && sbuf[2] == 0x54 && sbuf[3] == 0x31; // "BST1" = 0x31545342
    const bool isPortableState = hasValidSig && sbuf[536] != 0;

    if(isPortableState) {
        serializer s(sbuf.data(), sbuf.size());
        if(!emulator->unserialize(s)) {
            fclose(fp);
            MessageDialog("Replay error: ROM or savestate version mismatch.").error();
            showMessage("Replay error: ROM mismatch");
            return;
        }
    } else if(!hasValidSig) {
        fclose(fp);
        MessageDialog("Replay error: invalid initial state header.").error();
        showMessage("Replay error: invalid state");
        return;
    }

    g_replayPlayer.fp = fp;
    g_replayPlayer.paused = false;
    g_replayPlayer.finished = false;
    g_replayPlayer.spacePrev = false;
    g_replayPlayer.frame = 0;
    replayActive = true;
    netplay.config.num_players = 2;
    netplay.spectating = true;
    netplay.stats.showPlayersHud = true;
    program.mute &= ~Program::Mute::Always;
    netplayMode(Netplay::Running);
    showMessage(isPortableState
        ? "Playing Replay (Space=Pause, Esc=Close)"
        : "Playing Replay [Legacy State] (Space=Pause, Esc=Close)");
    updateStatus();
}

auto Program::netplaySpectateStart() -> void {
    SetUnhandledExceptionFilter(spectateCrashFilter);
    std::signal(SIGSEGV, spectateSignalHandler);
    std::signal(SIGABRT, spectateSignalHandler);
    std::set_terminate(spectateTerminateHandler);
    spectateLog("netplaySpectateStart host=%s p1=%s", (const char*)netplayServerHost, netplayP1Name ? (const char*)netplayP1Name : "(null)");
    spectateReceiverStop();
    spectateWatcherStop();
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    netplay.inputs.reset();
    netplay.inputs.append(Netplay::Buttons());
    netplay.inputs.append(Netplay::Buttons());
    emulator->connect(0, Netplay::Device::Gamepad);
    emulator->connect(1, Netplay::Device::Gamepad);

    netplayApplyDeterministicSettings();
    emulator->power();
    netplay.config.num_players = 2;
    netplay.spectating = true;
    netplay.disconnected = false;
    netplay.disconnectReason = 0;
    netplay.disconnectTimeMs = 0;
    program.mute &= ~Program::Mute::Always;
    netplayMode(Netplay::Running);

    // Open local UDP loopback chat bridge so spectators can press T to chat in-game
    if(netplay.chat.sock != ~uintptr_t(0)) {
        closesocket((SOCKET)netplay.chat.sock);
        netplay.chat.sock = ~uintptr_t(0);
    }
    {
        SOCKET cs = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if(cs != INVALID_SOCKET) {
            int opt = 1;
            setsockopt(cs, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
            u_long nb = 1;
            ioctlsocket(cs, FIONBIO, &nb);
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(7050);
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if(bind(cs, (sockaddr*)&addr, sizeof(addr)) == 0) {
                netplay.chat.sock = (uintptr_t)cs;
                netplay.chat.bridgePort = 7051;
            } else {
                closesocket(cs);
            }
        }
    }

    const uint64 hintStartMs = chrono::millisecond();
    netplay.chat.messages.reset();
    netplay.chat.messages.append({"HOTKEYS: T=Chat  Alt+Enter=Fullscreen", hintStartMs, 20000});
    netplay.chat.messages.append({"+/-=Vol  Backspace=Stats  Tab=Players", hintStartMs, 20000});

    {
        std::lock_guard<std::mutex> lk(g_spectateReceiver.mtx);
        g_spectateReceiver.serverHost = (const char*)netplayServerHost;
        g_spectateReceiver.p1Encoded = spectateUrlEncode(netplayP1Name ? (const char*)netplayP1Name : "PLAYER 1");
        g_spectateReceiver.viewerEncoded = spectateUrlEncode(netplayViewerName ? (const char*)netplayViewerName : "spectator");
        g_spectateReceiver.hasPendingState = false;
        g_spectateReceiver.pendingStateRaw.clear();
        g_spectateReceiver.inputQueue.clear();
        g_spectateReceiver.synced = false;
        g_spectateReceiver.bufferingDone = false;
        g_spectateReceiver.emptySinceMs = 0;
    }
    g_spectateReceiver.streamEnded.store(false);
    g_spectateReceiver.running.store(true);
    g_spectateReceiver.worker = std::thread([] { g_spectateReceiver.threadMain(); });
    if(netplayServerHost) {
        spectateWatcherStart(netplayServerHost, netplayP1Name ? netplayP1Name : string{"PLAYER 1"});
    }
    showMessage({"Live Spectate: ", netplayP1Name ? netplayP1Name : string{"P1"}, " vs ", netplayP2Name ? netplayP2Name : string{"P2"}});
}
#else
auto Program::netplaySpectateStart() -> void {}
#endif
