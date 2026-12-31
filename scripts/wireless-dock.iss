; SPDX-License-Identifier: GPL-3.0-only
; Invoke via build-windows.ps1 -Installer, after windeployqt.
#ifndef StageDir
  #error StageDir missing
#endif
#ifndef OutDir
  #error OutDir missing
#endif
#ifndef AppVersion
  #error AppVersion missing
#endif

#ifndef BuildNumber
  #error BuildNumber missing
#endif

[Setup]
AppId={{678750C7-B2AB-4DBB-B176-AC3BB64C5858}
AppName=Wireless Dock
AppVersion={#AppVersion}+{#BuildNumber}
VersionInfoVersion={#AppVersion}.{#BuildNumber}
VersionInfoProductTextVersion={#AppVersion}+{#BuildNumber}
AppPublisher=Wireless Dock
SetupIconFile=..\windows-client\wireless-dock.ico
UninstallDisplayIcon={app}\WirelessDockClient.exe
DefaultDirName={localappdata}\Programs\Wireless Dock
DefaultGroupName=Wireless Dock
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
SetupArchitecture=x64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.22000
OutputDir={#OutDir}
OutputBaseFilename=WirelessDockSetup-{#AppVersion}-{#BuildNumber}-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=no
RestartApplications=no
LicenseFile={#StageDir}\LICENSE.txt

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "startup"; Description: "Start Wireless Dock in the tray when I sign in"; GroupDescription: "At sign-in:"; Flags: unchecked checkablealone
Name: "startup\connect"; Description: "Connect to the paired Mac automatically"; Flags: unchecked dontinheritcheck

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{userprograms}\Wireless Dock"; Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\Wireless Dock"; Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"; Tasks: desktopicon
Name: "{userstartup}\Wireless Dock"; Filename: "{app}\WirelessDockClient.exe"; Parameters: "{code:AgentArgs}"; WorkingDir: "{app}"; Tasks: startup

[InstallDelete]
Type: files; Name: "{userstartup}\Wireless Dock.lnk"; Tasks: not startup; Check: InstalledShortcut('{userstartup}')
Type: files; Name: "{userdesktop}\Wireless Dock.lnk"; Tasks: not desktopicon; Check: InstalledShortcut('{userdesktop}')

[Run]
Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,Wireless Dock}"; Flags: nowait postinstall skipifsilent
Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"; Parameters: "--tray"; Flags: nowait; Check: RestartMode('tray')
Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"; Flags: nowait; Check: RestartMode('editor')

[Code]
function RestartMode(Mode: String): Boolean;
begin
  Result := WizardSilent and (ExpandConstant('{param:WDUPDATE|}') = Mode);
end;

function AgentArgs(Param: String): String;
begin
  Result := '--tray';
  if WizardIsTaskSelected('startup\connect') then
    Result := Result + ' --connect';
end;

function ShortcutTarget(Folder: String): String;
var
  Path: String;
  Shell, Link: Variant;
begin
  Path := ExpandConstant(Folder + '\Wireless Dock.lnk');
  Result := '';
  if FileExists(Path) then begin
    Shell := CreateOleObject('WScript.Shell');
    Link := Shell.CreateShortcut(Path);
    Result := Link.TargetPath;
  end;
end;

function InstalledShortcut(Folder: String): Boolean;
begin
  Result := CompareText(ShortcutTarget(Folder), ExpandConstant('{app}\WirelessDockClient.exe')) = 0;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Target: String;
  Attempt: Integer;
begin
  Result := '';
  if RestartMode('tray') or RestartMode('editor') then
    for Attempt := 1 to 150 do begin
      if not CheckForMutexes('Local\WirelessDockClient.Running') then break;
      Sleep(200);
    end;
  if CheckForMutexes('Local\WirelessDockClient.Running') then begin
    Result := 'Quit Wireless Dock from the tray before updating.';
    exit;
  end;
  if WizardIsTaskSelected('startup') then begin
    Target := ShortcutTarget('{userstartup}');
    if (Target <> '') and (CompareText(ExtractFileName(Target), 'WirelessDockClient.exe') <> 0) then
      Result := 'Another application uses the Wireless Dock shortcut in Startup. Clear the sign-in option to continue.';
  end;
end;
