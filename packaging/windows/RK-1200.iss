; RK-1200 Windows installer (Inno Setup 6).
; Built by CI:  ISCC /DAppVersion=x.y.z /DSourceDir=<folder with RK-1200.exe> /DRepoDir=<repo> RK-1200.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\build\src\app\RK1200_artefacts\Release"
#endif
#ifndef RepoDir
  #define RepoDir "..\.."
#endif

[Setup]
AppId={{7C1B4E2A-5D3F-4E8B-9A61-2F0C8D4B1200}
AppName=RK-1200
AppVersion={#AppVersion}
AppVerName=RK-1200 {#AppVersion}
AppPublisher=voyagersquare
AppPublisherURL=https://github.com/voyagersquare/RK-1200
DefaultDirName={autopf}\RK-1200
DefaultGroupName=RK-1200
DisableProgramGroupPage=yes
OutputBaseFilename=RK-1200-Setup-{#AppVersion}
OutputDir=Output
SetupIconFile={#RepoDir}\assets\icon\icon.ico
UninstallDisplayIcon={app}\RK-1200.exe
LicenseFile={#RepoDir}\LICENSE
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ChangesAssociations=yes
; Install for all users (admin) or just for me, as the user prefers.
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "associate"; Description: "Open .rk12 projects with RK-1200"; GroupDescription: "File types:"

[Files]
Source: "{#SourceDir}\RK-1200.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#RepoDir}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#RepoDir}\README.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#RepoDir}\docs\UPUTE.md"; DestDir: "{app}\docs"; DestName: "Upute.txt"; Flags: ignoreversion
Source: "{#RepoDir}\docs\ARCHITECTURE.md"; DestDir: "{app}\docs"; Flags: ignoreversion

[Dirs]
; The program also creates these on start-up; they are never removed on uninstall.
Name: "{userdocs}\RK-1200"; Flags: uninsneveruninstall
Name: "{userdocs}\RK-1200\Projects"; Flags: uninsneveruninstall
Name: "{userdocs}\RK-1200\Sounds"; Flags: uninsneveruninstall
Name: "{userdocs}\RK-1200\Sequences"; Flags: uninsneveruninstall
Name: "{userdocs}\RK-1200\Exports"; Flags: uninsneveruninstall
Name: "{userdocs}\RK-1200\Samples"; Flags: uninsneveruninstall

[Icons]
Name: "{autoprograms}\RK-1200\RK-1200"; Filename: "{app}\RK-1200.exe"
Name: "{autoprograms}\RK-1200\RK-1200 upute"; Filename: "{app}\docs\Upute.txt"
Name: "{autoprograms}\RK-1200\RK-1200 folder (Documents)"; Filename: "{userdocs}\RK-1200"
Name: "{autoprograms}\RK-1200\Uninstall RK-1200"; Filename: "{uninstallexe}"
Name: "{autodesktop}\RK-1200"; Filename: "{app}\RK-1200.exe"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\.rk12"; ValueType: string; ValueName: ""; ValueData: "RK1200.Project"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\.rk12snd"; ValueType: string; ValueName: ""; ValueData: "RK1200.Project"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\.rk12seq"; ValueType: string; ValueName: ""; ValueData: "RK1200.Project"; Flags: uninsdeletevalue; Tasks: associate
Root: HKA; Subkey: "Software\Classes\RK1200.Project"; ValueType: string; ValueName: ""; ValueData: "RK-1200 Project"; Flags: uninsdeletekey; Tasks: associate
Root: HKA; Subkey: "Software\Classes\RK1200.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\RK-1200.exe,0"; Tasks: associate
Root: HKA; Subkey: "Software\Classes\RK1200.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\RK-1200.exe"" ""%1"""; Tasks: associate

[Run]
Filename: "{app}\RK-1200.exe"; Description: "{cm:LaunchProgram,RK-1200}"; Flags: nowait postinstall skipifsilent
