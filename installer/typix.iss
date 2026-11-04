; Typix for Windows — Inno Setup script. Built by .github/workflows/windows.yml:
;   ISCC /DVersion=1.0.0 installer\typix.iss
; Installs for the current user (no administrator rights needed).

#ifndef Version
  #define Version "1.0.0"
#endif
#ifndef Source
  #define Source "..\dist\Typix"
#endif
#ifndef Icon
  #define Icon "..\build\icons\typix.ico"
#endif

[Setup]
AppId={{B3F1A6D2-7C4E-4E8B-9A1D-5F2C8E3B7A64}
AppName=Typix
AppVersion={#Version}
AppVerName=Typix {#Version}
AppPublisher=Bryal52
DefaultDirName={autopf}\Typix
DefaultGroupName=Typix
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=Typix-{#Version}-Setup
SetupIconFile={#Icon}
UninstallDisplayIcon={app}\Typix.exe
UninstallDisplayName=Typix
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
CloseApplications=force

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
russian.TaskLogin=Запускать при входе в систему
english.TaskLogin=Start at login
russian.TaskDesktop=Значок на рабочем столе
english.TaskDesktop=Desktop shortcut
russian.RunNow=Запустить Typix
english.RunNow=Start Typix

[Tasks]
Name: "login"; Description: "{cm:TaskLogin}"
Name: "desktop"; Description: "{cm:TaskDesktop}"; Flags: unchecked

[Files]
Source: "{#Source}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Typix"; Filename: "{app}\Typix.exe"
Name: "{autodesktop}\Typix"; Filename: "{app}\Typix.exe"; Tasks: desktop

[Registry]
; The same value Typix writes itself from "Start at login" in its menu.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Typix"; ValueData: """{app}\Typix.exe"""; Tasks: login; Flags: uninsdeletevalue

[Run]
Filename: "{app}\Typix.exe"; Description: "{cm:RunNow}"; Flags: nowait postinstall runasoriginaluser

[UninstallRun]
Filename: "{cmd}"; Parameters: "/C taskkill /IM Typix.exe /F"; Flags: runhidden; RunOnceId: "StopTypix"
