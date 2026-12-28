#include "../bsnes.hpp"
#include "platform.cpp"
#include "game.cpp"
#include "game-pak.cpp"
#include "game-rom.cpp"
#include "paths.cpp"
#include "states.cpp"
#include "movies.cpp"
#include "rewind.cpp"
#include "netplay-stress.cpp"
#include "netplay.cpp"
#include "video.cpp"
#include "audio.cpp"
#include "input.cpp"
#include "utility.cpp"
#include "patch.cpp"
#include "hacks.cpp"
#include "filter.cpp"
#include "viewport.cpp"
Program program;

auto Program::create() -> void {
  Emulator::platform = this;

  presentation.create();
  presentation.setVisible();
  presentation.viewport.setFocused();

  settingsWindow.create();
  videoSettings.create();
  audioSettings.create();
  inputSettings.create();
  hotkeySettings.create();
  pathSettings.create();
  emulatorSettings.create();
  enhancementSettings.create();
  compatibilitySettings.create();
  driverSettings.create();

  toolsWindow.create();
  cheatFinder.create();
  cheatDatabase.create();
  cheatWindow.create();
  cheatEditor.create();
  stateWindow.create();
  stateManager.create();
  manifestViewer.create();

  netplayWindow.create();

  if(settings.general.crashed) {
    settings.video.driver = ruby::Video::safestDriver();
    settings.audio.driver = ruby::Audio::safestDriver();
    settings.input.driver = ruby::Input::safestDriver();
  }
  if(settings.video.driver == "None" || !settings.video.driver) settings.video.driver = ruby::Video::safestDriver();
  if(settings.audio.driver == "None" || !settings.audio.driver) settings.audio.driver = ruby::Audio::safestDriver();
  if(settings.input.driver == "None" || !settings.input.driver) settings.input.driver = ruby::Input::safestDriver();

  settings.general.crashed = true;
  settings.save();
  updateVideoDriver(presentation);
  updateAudioDriver(presentation);
  updateInputDriver(presentation);
  settings.general.crashed = false;
  settings.save();

  driverSettings.videoDriverChanged();
  driverSettings.audioDriverChanged();
  driverSettings.inputDriverChanged();

  if(gameQueue) load();
  if(settings.video.startupMode == "Fullscreen" && emulator->loaded()) {
    toggleVideoFullScreen();
  } else if(settings.video.startupMode == "Maximized") {
    presentation.setMaximized(true);
  }

  Application::onMain({&Program::main, this});
}

auto Program::main() -> void {
  {
    static uint pollCounter = 0;
    static uint64 lastMtime = inode::timestamp(settings.location, inode::time::modify);
    if(++pollCounter >= 30) {
      pollCounter = 0;
      uint64 curMtime = inode::timestamp(settings.location, inode::time::modify);
      if(curMtime && curMtime != lastMtime) {
        lastMtime = curMtime;
        settings.Markup::Node::operator=(BML::unserialize(string::read(settings.location), " "));
        settings.process(true);
        updateVideoShader();
        updateVideoPalette();
        updateVideoEffects();
        updateVideoBlocking();
        updateAudioEffects();
        updateAudioFrequency();
        updateAudioLatency();
        updateAudioBlocking();
        updateAudioDynamic();
        inputManager.initialize();
      }
    }
  }
  updateStatus();
  video.poll();

#ifdef _WIN32
  if(focused()) {
    static bool altEnterPrev = false;
    const bool altDown = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool enterDown = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
    const bool altEnterNow = altDown && enterDown;
    if(altEnterNow && !altEnterPrev) {
      netplay.chat.blockUntilCloseKeyUp = true;
      toggleVideoFullScreen();
    }
    altEnterPrev = altEnterNow;

    if(!netplay.chat.typing) {
      static bool volDownPrev = false;
      static bool volUpPrev = false;
      static uint64 volDownNextMs = 0;
      static uint64 volUpNextMs = 0;
      static bool volDirty = false;
      const uint64 nowMs = chrono::millisecond();
      const bool volDownNow = ((GetAsyncKeyState(VK_OEM_MINUS) & 0x8000) != 0)
                           || ((GetAsyncKeyState(VK_SUBTRACT)  & 0x8000) != 0);
      const bool volUpNow   = ((GetAsyncKeyState(VK_OEM_PLUS)  & 0x8000) != 0)
                           || ((GetAsyncKeyState(VK_ADD)       & 0x8000) != 0);
      if(volDownNow && (!volDownPrev || nowMs >= volDownNextMs)) {
        settings.audio.volume = (settings.audio.volume >= 5) ? (settings.audio.volume - 5) : 0;
        updateAudioEffects();
        volumeOsdTimeMs = nowMs;
        volDirty = true;
        volDownNextMs = nowMs + (volDownPrev ? 60 : 280);
      }
      if(volUpNow && (!volUpPrev || nowMs >= volUpNextMs)) {
        settings.audio.volume = min(200u, settings.audio.volume + 5);
        updateAudioEffects();
        volumeOsdTimeMs = nowMs;
        volDirty = true;
        volUpNextMs = nowMs + (volUpPrev ? 60 : 280);
      }
      if(volDirty && !volDownNow && !volUpNow) {
        settings.save();
        volDirty = false;
      }
      volDownPrev = volDownNow;
      volUpPrev = volUpNow;
    }
  }
#endif
  if(netplay.mode == Netplay::Running) {
    netplayPollChat();
  }

  if(Application::modal()) {
    audio.clear();
    //keep netplay alive during window drags/resizes, muted since frame pacing is irregular here
    mute |= Mute::Modal;
    netplayRun();
    return;
  }
  mute &= ~Mute::Modal;

  inputManager.poll();
  if(!netplay.chat.typing) {
    inputManager.pollHotkeys();
  }

  static bool previouslyInactive = true;
  bool currentlyInactive = inactive();

  // check if emulator has transitioned from active to inactive or vice versa
  if(previouslyInactive != currentlyInactive) {
    previouslyInactive = currentlyInactive;
    Application::setScreenSaver(currentlyInactive || settings.general.screenSaver);
  }

  if(currentlyInactive) {
    if(netplay.mode == Netplay::Running && netplay.disconnected) {
      netplayRun();
      return;
    }
    audio.clear();
    usleep(20 * 1000);
    if(settings.emulator.runAhead.frames == 0) viewportRefresh();
    return;
  }

  if(netplayRun()) return;

  rewindRun();

  if(!settings.emulator.runAhead.frames || fastForwarding || rewinding) {
    emulator->run();
  } else {
    emulator->setRunAhead(true);
    emulator->run();
    auto state = emulator->serialize(0);
    if(settings.emulator.runAhead.frames >= 2) emulator->run();
    if(settings.emulator.runAhead.frames >= 3) emulator->run();
    if(settings.emulator.runAhead.frames >= 4) emulator->run();
    emulator->setRunAhead(false);
    emulator->run();
    state.setMode(serializer::Mode::Load);
    emulator->unserialize(state);
  }
  if(!fastForwarding && !rewinding) {
    offlineReplayRecordFrame();
  }

  if(emulatorSettings.autoSaveMemory.checked()) {
    auto currentTime = chrono::timestamp();
    if(currentTime - autoSaveTime >= settings.emulator.autoSaveMemory.interval) {
      autoSaveTime = currentTime;
      emulator->save();
    }
  }
}

auto Program::quit() -> void {
  //make closing the program feel more responsive
  presentation.setVisible(false);
  Application::processEvents();

  //in case the emulator was closed prior to initialization completing:
  settings.general.crashed = false;

  netplayStop();
  offlineReplayRecordStop();
  unload();
  settings.save();
  video.reset();
  audio.reset();
  input.reset();

  #if defined(PLATFORM_WINDOWS)
  //in rare cases, when Application::exit() calls exit(0), a crash will occur.
  //this seems to be due to the internal state of certain ruby drivers.
  auto processID = GetCurrentProcessId();
  auto handle = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, true, processID);
  TerminateProcess(handle, 0);
  #endif

  Application::exit();
}
