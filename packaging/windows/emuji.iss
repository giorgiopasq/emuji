; SPDX-License-Identifier: GPL-3.0-or-later
; Emuji for Windows: the installer (Inno Setup 6).
;
; iscc /DAppVersion=0.35.2 /DSourceDir=<folder with emuji.exe> /DOutputDir=<dir> emuji.iss
;
; - For the current user by default, in %LOCALAPPDATA%\Programs\Emuji: no
;   administrator rights asked. "For all users" installs in Program Files.
; - Start menu entry, desktop icon if wanted, uninstall from Settings > Apps.
; - Installing a new version over an old one replaces the program; the
;   folder is always Emuji's own, so what an old version left there goes.
; - Uninstalling removes the program only. Games, saves, BIOS, downloaded
;   firmware and settings stay; the downloaded emulators go only if asked.

#ifndef AppVersion
  #error AppVersion is required (/DAppVersion=x.y.z)
#endif
#ifndef SourceDir
  #error SourceDir is required (/DSourceDir=...)
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif

[Setup]
AppId={{6B1E2C7A-4F3D-4E8B-9A51-0E7D2C9F4A11}
AppName=Emuji
AppVersion={#AppVersion}
AppVerName=Emuji {#AppVersion}
AppPublisher=Emuji
AppPublisherURL=https://github.com/giorgiopasq/emuji
AppSupportURL=https://github.com/giorgiopasq/emuji/issues
AppUpdatesURL=https://github.com/giorgiopasq/emuji/releases
DefaultDirName={autopf}\Emuji
DisableDirPage=yes
DefaultGroupName=Emuji
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=Emuji-{#AppVersion}-windows-x64-setup
SetupIconFile=emuji.ico
UninstallDisplayIcon={app}\emuji.exe
UninstallDisplayName=Emuji
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"

[CustomMessages]
en.RemoveCores=Also delete the emulators Emuji downloaded?%n%nYour games, saves, BIOS and settings stay in any case. The emulators are downloaded again if you reinstall Emuji.
it.RemoveCores=Eliminare anche gli emulatori scaricati da Emuji?%n%nGiochi, salvataggi, BIOS e impostazioni restano in ogni caso. Gli emulatori vengono riscaricati se reinstalli Emuji.
fr.RemoveCores=Supprimer aussi les émulateurs téléchargés par Emuji ?%n%nTes jeux, sauvegardes, BIOS et réglages restent dans tous les cas. Les émulateurs seront téléchargés à nouveau si tu réinstalles Emuji.
de.RemoveCores=Auch die von Emuji heruntergeladenen Emulatoren löschen?%n%nSpiele, Spielstände, BIOS und Einstellungen bleiben in jedem Fall erhalten. Die Emulatoren werden bei einer Neuinstallation erneut heruntergeladen.
es.RemoveCores=¿Eliminar también los emuladores que descargó Emuji?%n%nTus juegos, partidas guardadas, BIOS y ajustes se conservan en cualquier caso. Los emuladores se vuelven a descargar si reinstalas Emuji.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[InstallDelete]
; A new version replaces the old one entirely (Qt's DLLs and plugins
; change between versions). {app} is always Emuji's own folder.
Type: filesandordirs; Name: "{app}\*"

[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Emuji"; Filename: "{app}\emuji.exe"
Name: "{autodesktop}\Emuji"; Filename: "{app}\emuji.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\emuji.exe"; Description: "{cm:LaunchProgram,Emuji}"; Flags: nowait postinstall skipifsilent

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Cores: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    // Only the emulators (%LOCALAPPDATA%\emuji\cores), only if asked, "no"
    // first. Everything else in %LOCALAPPDATA%\emuji may be the user's
    // saves or firmware: never touched.
    Cores := ExpandConstant('{localappdata}\emuji\cores');
    if DirExists(Cores) and not UninstallSilent then
      if SuppressibleMsgBox(CustomMessage('RemoveCores'), mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES then
        DelTree(Cores, True, True, True);
  end;
end;
