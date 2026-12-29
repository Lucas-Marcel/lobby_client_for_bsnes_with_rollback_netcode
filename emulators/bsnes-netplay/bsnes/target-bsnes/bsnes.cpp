#include "bsnes.hpp"
#include <sfc/interface/interface.hpp>
Video video;
Audio audio;
Input input;
unique_pointer<Emulator::Interface> emulator;

auto locate(string name) -> string {
  string location = {Path::program(), name};
  if(inode::exists(location)) return location;

  location = {Path::userData(), "bsnes/", name};
  if(inode::exists(location)) return location;

  directory::create({Path::userSettings(), "bsnes/"});
  return {Path::userSettings(), "bsnes/", name};
}

#include <nall/main.hpp>
auto nall::main(Arguments arguments) -> void {
  settings.location = locate("settings.bml");

  for(auto argument : arguments) {
    if(argument == "--fullscreen") {
      program.startFullScreen = true;
    } else if(argument.beginsWith("--stress-test=")) {
      program.stressTestFrameLimit = argument.trimLeft("--stress-test=", 1L).natural();
      program.stressTestEnabled = true;
    } else if(argument.beginsWith("--frames=")) {
      program.stressTestFrameLimit = argument.trimLeft("--frames=", 1L).natural();
    } else if(argument.beginsWith("--stress-distance=")) {
      program.stressTestCheckDistance = argument.trimLeft("--stress-distance=", 1L).natural();
    } else if(argument.beginsWith("--stress-players=")) {
      program.stressTestPlayers = argument.trimLeft("--stress-players=", 1L).natural();
    } else if(argument.beginsWith("--stress-seed=")) {
      program.stressTestSeed = argument.trimLeft("--stress-seed=", 1L).natural();
    } else if(argument.beginsWith("--locale=")) {
      Application::locale().scan(locate("Locale/"));
      Application::locale().select(argument.trimLeft("--locale=", 1L));
    } else if(argument.beginsWith("--settings=")) {
      settings.location = argument.trimLeft("--settings=", 1L);
    } else if(argument.beginsWith("--netplay-host=")) {
      program.netplayAutoStart = true;
      program.netplayLocalPlayer = 0;
      program.netplayPort = argument.trimLeft("--netplay-host=", 1L).natural();
    } else if(argument.beginsWith("--netplay-join=")) {
      program.netplayAutoStart = true;
      program.netplayLocalPlayer = 1;
      program.netplayPort = argument.trimLeft("--netplay-join=", 1L).natural();
    } else if(argument.beginsWith("--netplay-peer=")) {
      program.netplayPeers.append(argument.trimLeft("--netplay-peer=", 1L));
    } else if(argument.beginsWith("--netplay-delay=")) {
      program.netplayDelay = argument.trimLeft("--netplay-delay=", 1L).natural();
    } else if(argument.beginsWith("--netplay-runahead=")) {
      program.netplayRunAhead = (int8)min(argument.trimLeft("--netplay-runahead=", 1L).natural(), 3u);
    } else if(argument.beginsWith("--netplay-rollback=")) {
      program.netplayRollback = argument.trimLeft("--netplay-rollback=", 1L).natural();
    } else if(argument.beginsWith("--netplay-p1=")) {
      program.netplayP1Name = argument.trimLeft("--netplay-p1=", 1L);
    } else if(argument.beginsWith("--netplay-p2=")) {
      program.netplayP2Name = argument.trimLeft("--netplay-p2=", 1L);
    } else if(argument.beginsWith("--netplay-format=")) {
      program.netplayFormat = argument.trimLeft("--netplay-format=", 1L).natural();
    } else if(argument.beginsWith("--netplay-mode=")) {
      program.netplayConnMode = argument.trimLeft("--netplay-mode=", 1L);
    } else if(argument.beginsWith("--netplay-server=")) {
      program.netplayServerHost = argument.trimLeft("--netplay-server=", 1L);
    } else if(argument == "--netplay-spectate") {
      program.netplaySpectateMode = true;
    } else if(argument.beginsWith("--netplay-viewer=")) {
      program.netplayViewerName = argument.trimLeft("--netplay-viewer=", 1L);
    } else if(argument == "--speedrun") {
      program.speedrunMode = true;
    } else if(argument.beginsWith("--speedrun-out=")) {
      program.speedrunMode = true;
      program.speedrunResultPath = argument.trimLeft("--speedrun-out=", 1L);
    } else if(argument == "--input-settings") {
      program.openInputSettings = true;
    } else if(argument.beginsWith("--replay-out=")) {
      program.replayRecordPath = argument.trimLeft("--replay-out=", 1L).trim("\"", "\"");
    } else if(argument.beginsWith("--replay=")) {
      program.replayPlayPath = argument.trimLeft("--replay=", 1L).trim("\"", "\"");
    } else if(argument.beginsWith("--match-result-out=")) {
      program.matchResultPath = argument.trimLeft("--match-result-out=", 1L).trim("\"", "\"");
    } else if(argument.beginsWith("--match-rule-p1-hp=")) {
      program.matchP1HpAddr = (uint32)argument.trimLeft("--match-rule-p1-hp=", 1L).hex();
    } else if(argument.beginsWith("--match-rule-p2-hp=")) {
      program.matchP2HpAddr = (uint32)argument.trimLeft("--match-rule-p2-hp=", 1L).hex();
    } else if(argument.beginsWith("--match-rule-p1-rounds=")) {
      program.matchP1RoundsAddr = (uint32)argument.trimLeft("--match-rule-p1-rounds=", 1L).hex();
    } else if(argument.beginsWith("--match-rule-p2-rounds=")) {
      program.matchP2RoundsAddr = (uint32)argument.trimLeft("--match-rule-p2-rounds=", 1L).hex();
    } else if(argument.beginsWith("--match-rule-rounds=")) {
      program.matchRoundsToWin = max(1u, (uint32)argument.trimLeft("--match-rule-rounds=", 1L).natural());
    } else if(argument.beginsWith("--match-rule-max-hp=")) {
      program.matchMaxHp = max(1u, (uint32)argument.trimLeft("--match-rule-max-hp=", 1L).natural());
    } else if(argument.beginsWith("--match-rule-min-frames=")) {
      program.matchMinFrames = (uint32)argument.trimLeft("--match-rule-min-frames=", 1L).natural();
    } else if(inode::exists(argument)) {
      //game without option
      program.gameQueue.append({"Auto;", argument});
    } else if(argument.find(";")) {
      //game with option
      auto game = argument.split(";", 1L);
      if(inode::exists(game.last())) program.gameQueue.append(argument);
    }
  }

  settings.load();
  Application::setName("bsnes");
  Application::setToolTips(settings.general.toolTips);

  Instances::presentation.construct();
  Instances::settingsWindow.construct();
  Instances::cheatDatabase.construct();
  Instances::cheatWindow.construct();
  Instances::stateWindow.construct();
  Instances::toolsWindow.construct();
  Instances::netplayWindow.construct();
  emulator = new SuperFamicom::Interface;
  program.create();
  if(program.openInputSettings) {
    settingsWindow.show(2);
  }

  if(program.replayPlayPath && emulator->loaded()) {
    program.netplayReplayPlayStart();
  } else if(program.stressTestEnabled && emulator->loaded()) {
    program.netplayStressStart(program.stressTestPlayers, program.stressTestCheckDistance);
  } else if(program.netplaySpectateMode && emulator->loaded()) {
    program.netplaySpectateStart();
  } else if(program.netplayAutoStart && emulator->loaded() && program.netplayPeers) {
    vector<string> spectators;
    program.netplayStart(
      program.netplayPort,
      program.netplayLocalPlayer,
      program.netplayRollback,
      program.netplayDelay,
      program.netplayPeers,
      spectators,
      true
    );
  } else if(program.replayRecordPath && emulator->loaded()) {
    program.offlineReplayRecordStart();
  }

  Application::run();
  Instances::presentation.destruct();
  Instances::settingsWindow.destruct();
  Instances::cheatDatabase.destruct();
  Instances::cheatWindow.destruct();
  Instances::stateWindow.destruct();
  Instances::toolsWindow.destruct();
  Instances::netplayWindow.destruct();
}
