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
AppPublisher=Wireless Dock
UninstallDisplayIcon={app}\WirelessDockClient.exe
DefaultDirName={localappdata}\Programs\Wireless Dock
DefaultGroupName=Wireless Dock
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.22000
OutputDir={#OutDir}
OutputBaseFilename=WirelessDockSetup-{#AppVersion}-{#BuildNumber}-x64
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
LicenseFile={#StageDir}\LICENSE.txt

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{userprograms}\Wireless Dock"; Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"
Name: "{userdesktop}\Wireless Dock"; Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\WirelessDockClient.exe"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,Wireless Dock}"; Flags: nowait postinstall skipifsilent unchecked
