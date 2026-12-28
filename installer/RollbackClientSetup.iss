#ifndef AppVersion
  #define AppVersion "1.0.0"
#endif
#ifexist "branding.iss"
  #include "branding.iss"
#endif
#ifndef CustomAppName
  #define CustomAppName "Rollback Client"
#endif
#ifndef CustomExeName
  #define CustomExeName "rollback_client.exe"
#endif
#ifndef CustomOutputBaseFilename
  #define CustomOutputBaseFilename "RollbackClientSetup-v" + AppVersion
#endif
#ifndef CustomDefaultDirName
  #define CustomDefaultDirName "C:\RollbackClient"
#endif

[Setup]
AppId={{9A3E5F12-7D4C-4B8E-9E21-5A8D3C6B1F04}
AppName={#CustomAppName}
AppVersion={#AppVersion}
AppPublisher=Rollback Netcode Lobby
DefaultDirName={#CustomDefaultDirName}
DisableDirPage=no
DefaultGroupName={#CustomAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir=output
OutputBaseFilename={#CustomOutputBaseFilename}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
CloseApplicationsFilter={#CustomExeName},rollback_client.exe,bsnes.exe
RestartApplications=no
UninstallDisplayIcon={app}\{#CustomExeName}
#ifdef CustomIconFile
SetupIconFile={#CustomIconFile}
#endif

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Dirs]
Name: "{app}\roms\bsnes"
Name: "{app}\assets\thumbnails\bsnes"

[Files]
Source: "..\build\{#CustomExeName}"; DestDir: "{app}"; Flags: ignoreversion
#ifexist "..\build\server_host.txt"
Source: "..\build\server_host.txt"; DestDir: "{app}"; Flags: ignoreversion
#endif
#ifexist "..\build\rompack_url.txt"
Source: "..\build\rompack_url.txt"; DestDir: "{app}"; Flags: ignoreversion
#endif
#ifexist "..\build\rompack_translated_url.txt"
Source: "..\build\rompack_translated_url.txt"; DestDir: "{app}"; Flags: ignoreversion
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
Name: "{group}\{#CustomAppName}"; Filename: "{app}\{#CustomExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#CustomExeName}"
Name: "{autodesktop}\{#CustomAppName}"; Filename: "{app}\{#CustomExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#CustomExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#CustomExeName}"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,{#CustomAppName}}"; Flags: nowait postinstall skipifsilent
Filename: "{app}\{#CustomExeName}"; WorkingDir: "{app}"; Flags: nowait; Check: WizardSilent

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    if MsgBox('Do you want to keep your ROMs, profile, and speedrun records?', mbConfirmation, MB_YESNO or MB_DEFBUTTON1) = IDNO then
    begin
      DelTree(ExpandConstant('{app}'), True, True, True);
    end;
  end;
end;
