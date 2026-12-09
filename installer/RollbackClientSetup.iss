#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif

[Setup]
AppId={{9A3E5F12-7D4C-4B8E-9E21-5A8D3C6B1F04}
AppName=Rollback Client
AppVersion={#AppVersion}
AppPublisher=Rollback Netcode Lobby
DefaultDirName=C:\RollbackClient
DisableDirPage=no
DefaultGroupName=Rollback Client
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir=output
OutputBaseFilename=RollbackClientSetup-v{#AppVersion}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
CloseApplicationsFilter=rollback_client.exe,bsnes.exe
RestartApplications=no
UninstallDisplayIcon={app}\rollback_client.exe
SetupIconFile=..\assets\icons\bbattle.ico

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Dirs]
Name: "{app}\roms\bsnes"
Name: "{app}\assets\thumbnails\bsnes"

[Files]
Source: "..\build\rollback_client.exe"; DestDir: "{app}"; Flags: ignoreversion
#ifexist "..\build\server_host.txt"
Source: "..\build\server_host.txt"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "output\version.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\SDL2.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\libgcc_s_seh-1.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\libstdc++-6.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\libwinpthread-1.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\emulators\bsnes-netplay\bsnes\out\bsnes.exe"; DestDir: "{app}\emulators\bsnes"; Flags: ignoreversion
Source: "..\build\libgcc_s_seh-1.dll"; DestDir: "{app}\emulators\bsnes"; Flags: ignoreversion
Source: "..\build\libstdc++-6.dll"; DestDir: "{app}\emulators\bsnes"; Flags: ignoreversion
Source: "..\build\libwinpthread-1.dll"; DestDir: "{app}\emulators\bsnes"; Flags: ignoreversion
Source: "..\assets\icons\*"; DestDir: "{app}\assets\icons"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\assets\sounds\*"; DestDir: "{app}\assets\sounds"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\assets\thumbnails\*"; DestDir: "{app}\assets\thumbnails"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\Rollback Client"; Filename: "{app}\rollback_client.exe"; WorkingDir: "{app}"; IconFilename: "{app}\rollback_client.exe"
Name: "{autodesktop}\Rollback Client"; Filename: "{app}\rollback_client.exe"; WorkingDir: "{app}"; IconFilename: "{app}\rollback_client.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\rollback_client.exe"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,Rollback Client}"; Flags: nowait postinstall skipifsilent
Filename: "{app}\rollback_client.exe"; WorkingDir: "{app}"; Flags: nowait; Check: WizardSilent
