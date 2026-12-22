; ODRYSS per-user Windows installer.
; The portable ZIP remains the payload consumed by the built-in updater.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppVersionInfo
  #define AppVersionInfo "0.0.0.0"
#endif

[Setup]
AppId={{A31551C8-3AB1-4DA4-8F7E-EF5C0D6F3C21}
AppName=ODRYSS
AppVersion={#AppVersion}
AppVerName=ODRYSS {#AppVersion}
AppPublisher=ODRYSS
AppPublisherURL=https://github.com/ayoItzzseb/odryss-browser
AppSupportURL=https://github.com/ayoItzzseb/odryss-browser/issues
AppUpdatesURL=https://github.com/ayoItzzseb/odryss-browser/releases/latest
DefaultDirName={localappdata}\Programs\ODRYSS
DefaultGroupName=ODRYSS
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
SetupIconFile=..\assets\branding\odryss.ico
LicenseFile=..\LICENSE
UninstallDisplayName=ODRYSS {#AppVersion}
UninstallDisplayIcon={app}\odryss.exe
OutputDir=..\dist
OutputBaseFilename=ODRYSS-Setup-{#AppVersion}
VersionInfoVersion={#AppVersionInfo}
VersionInfoCompany=ODRYSS
VersionInfoDescription=ODRYSS Web Browser Installer
VersionInfoProductName=ODRYSS
VersionInfoProductVersion={#AppVersion}
WizardStyle=modern
Compression=lzma2
SolidCompression=yes

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional shortcuts:"; Flags: unchecked

[Files]
Source: "..\dist\package\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "odryss_tests.exe,libcef.lib"

[Icons]
Name: "{autoprograms}\ODRYSS"; Filename: "{app}\odryss.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\ODRYSS"; Filename: "{app}\odryss.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\odryss.exe"; Description: "Launch ODRYSS"; Flags: nowait postinstall skipifsilent
