; DOPE Download Manager — Official Windows Setup & Uninstaller (Inno Setup 6)
; Compiles cleanly to: dist\dope-setup-win64.exe

#define MyAppName "DOPE Download Manager"
#define MyAppShortName "DOPE"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "Rashid Ali"
#define MyAppURL "https://github.com/Dopevibe/dope"
#define MyAppExeName "dope.exe"

; Once published to Chrome Web Store / Edge Add-ons, paste the 32-char Store ID below
; so Chrome, Brave, Edge, Opera, and Vivaldi automatically prompt "Enable DOPE extension?" on launch (just like IDM).
#define DopeChromeWebStoreId ""
#define DopeEdgeAddonsId ""

[Setup]
AppId={{8E74A2C1-4B58-4D9F-A62D-9D0E3C7A1F2B}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}/issues
AppUpdatesURL={#MyAppURL}/releases
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
AllowNoIcons=yes
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=dope-setup-win64
SetupIconFile=..\resources\dope.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppName}
WizardStyle=modern
WizardImageFile=wizard_sidebar.bmp
WizardSmallImageFile=wizard_small.bmp
WizardImageStretch=yes
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
CloseApplications=force
CloseApplicationsFilter=*.exe
RestartApplications=no
DisableWelcomePage=no
DisableReadyPage=no
ChangesAssociations=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel1=Welcome to {#MyAppName}
WelcomeLabel2=This setup installs {#MyAppName} on your computer.%n%nDOPE handles fast multi-connection downloads, browser videos, and BitTorrent files in one lightweight desktop app.
FinishedHeadingLabel={#MyAppName} is Ready
FinishedLabel=DOPE has been installed and its browser bridge is registered.%n%nClick Finish to close Setup and start downloading.

[Types]
Name: "full"; Description: "Full installation (recommended)"
Name: "compact"; Description: "Desktop application only"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

[Components]
Name: "app"; Description: "DOPE Desktop Application (required)"; Types: full compact custom; Flags: fixed
Name: "browser"; Description: "Browser Integration Bridge (Chrome, Brave, Edge, Opera, Vivaldi, Firefox)"; Types: full
Name: "torrent_assoc"; Description: "Register DOPE for magnet: links and .torrent files"; Types: full

[Tasks]
Name: "desktopicon"; Description: "Create a &Desktop shortcut"; GroupDescription: "Additional options:"
Name: "startup"; Description: "Start DOPE silently in the system tray when Windows starts"; GroupDescription: "Additional options:"; Flags: unchecked

[Files]
; Core executables
Source: "..\build\dope.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\dope-msg-host.exe"; DestDir: "{app}"; Components: app browser; Flags: ignoreversion

; Qt 6 & MinGW runtime DLLs (deployed via windeployqt + deploy.ps1)
Source: "..\build\Qt6Core.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\Qt6Gui.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\Qt6Network.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\Qt6Svg.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\Qt6Widgets.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\libgcc_s_seh-1.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\libstdc++-6.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\libwinpthread-1.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\build\D3Dcompiler_47.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\build\opengl32sw.dll"; DestDir: "{app}"; Components: app; Flags: ignoreversion skipifsourcedoesntexist

; Qt 6 plugins
Source: "..\build\platforms\*"; DestDir: "{app}\platforms"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\build\styles\*"; DestDir: "{app}\styles"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\build\imageformats\*"; DestDir: "{app}\imageformats"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\build\iconengines\*"; DestDir: "{app}\iconengines"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\build\tls\*"; DestDir: "{app}\tls"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist
Source: "..\build\networkinformation\*"; DestDir: "{app}\networkinformation"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist
Source: "..\build\generic\*"; DestDir: "{app}\generic"; Components: app; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist

; Browser extension bundle + bridge registration helper
Source: "..\extension\*"; DestDir: "{app}\extension"; Components: browser; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "com.dope.download_manager*.json"
Source: "setup_browser_bridge.ps1"; DestDir: "{app}\scripts"; Components: browser; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Components: app; Flags: ignoreversion skipifsourcedoesntexist

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"
Name: "{group}\Browser Extension Folder"; Filename: "{app}\extension"; Components: browser
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
; Optional Launch at Windows Startup
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "DOPE Download Manager"; ValueData: """{app}\{#MyAppExeName}"" --minimized"; Tasks: startup; Flags: uninsdeletevalue

; Browser Native Messaging Host Registration (all major Chromium browsers + Firefox)
Root: HKCU; Subkey: "Software\Google\Chrome\NativeMessagingHosts\com.dope.download_manager"; ValueType: string; ValueName: ""; ValueData: "{app}\extension\com.dope.download_manager.json"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\BraveSoftware\Brave-Browser\NativeMessagingHosts\com.dope.download_manager"; ValueType: string; ValueName: ""; ValueData: "{app}\extension\com.dope.download_manager.json"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Microsoft\Edge\NativeMessagingHosts\com.dope.download_manager"; ValueType: string; ValueName: ""; ValueData: "{app}\extension\com.dope.download_manager.json"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Opera Software\Opera Stable\NativeMessagingHosts\com.dope.download_manager"; ValueType: string; ValueName: ""; ValueData: "{app}\extension\com.dope.download_manager.json"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Vivaldi\NativeMessagingHosts\com.dope.download_manager"; ValueType: string; ValueName: ""; ValueData: "{app}\extension\com.dope.download_manager.json"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Chromium\NativeMessagingHosts\com.dope.download_manager"; ValueType: string; ValueName: ""; ValueData: "{app}\extension\com.dope.download_manager.json"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Mozilla\NativeMessagingHosts\com.dope.download_manager"; ValueType: string; ValueName: ""; ValueData: "{app}\extension\com.dope.download_manager.firefox.json"; Components: browser; Flags: uninsdeletekey

; IDM-style Automatic Browser Extension Prompt (activates automatically once DopeChromeWebStoreId is set)
#if DopeChromeWebStoreId != ""
Root: HKCU; Subkey: "Software\Google\Chrome\Extensions\{#DopeChromeWebStoreId}"; ValueType: string; ValueName: "update_url"; ValueData: "https://clients2.google.com/service/update2/crx"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\BraveSoftware\Brave-Browser\Extensions\{#DopeChromeWebStoreId}"; ValueType: string; ValueName: "update_url"; ValueData: "https://clients2.google.com/service/update2/crx"; Components: browser; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Vivaldi\Extensions\{#DopeChromeWebStoreId}"; ValueType: string; ValueName: "update_url"; ValueData: "https://clients2.google.com/service/update2/crx"; Components: browser; Flags: uninsdeletekey
#endif
#if DopeEdgeAddonsId != ""
Root: HKCU; Subkey: "Software\Microsoft\Edge\Extensions\{#DopeEdgeAddonsId}"; ValueType: string; ValueName: "update_url"; ValueData: "https://edge.microsoft.com/extensionwebstorebase/v1/crx"; Components: browser; Flags: uninsdeletekey
#endif

; Windows Shell Associations (magnet: & .torrent in "Default Apps" / "Open with")
Root: HKCU; Subkey: "Software\Classes\DOPE.Magnet"; ValueType: string; ValueName: ""; ValueData: "DOPE Download Manager — Magnet Link"; Components: torrent_assoc; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\DOPE.Magnet"; ValueType: string; ValueName: "URL Protocol"; ValueData: ""; Components: torrent_assoc
Root: HKCU; Subkey: "Software\Classes\DOPE.Magnet\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"",0"; Components: torrent_assoc
Root: HKCU; Subkey: "Software\Classes\DOPE.Magnet\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Components: torrent_assoc

Root: HKCU; Subkey: "Software\Classes\DOPE.Torrent"; ValueType: string; ValueName: ""; ValueData: "DOPE Download Manager — Torrent File"; Components: torrent_assoc; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\DOPE.Torrent\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"",0"; Components: torrent_assoc
Root: HKCU; Subkey: "Software\Classes\DOPE.Torrent\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Components: torrent_assoc

Root: HKCU; Subkey: "Software\Classes\Applications\dope.exe"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "{#MyAppName}"; Components: torrent_assoc; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\Applications\dope.exe\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"",0"; Components: torrent_assoc
Root: HKCU; Subkey: "Software\Classes\Applications\dope.exe\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#MyAppExeName}"" ""%1"""; Components: torrent_assoc
Root: HKCU; Subkey: "Software\Classes\Applications\dope.exe\SupportedTypes"; ValueType: string; ValueName: ".torrent"; ValueData: ""; Components: torrent_assoc

Root: HKCU; Subkey: "Software\DOPE\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "{#MyAppName}"; Components: torrent_assoc; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\DOPE\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Fast multi-connection, media, and BitTorrent download manager."; Components: torrent_assoc
Root: HKCU; Subkey: "Software\DOPE\Capabilities"; ValueType: string; ValueName: "ApplicationIcon"; ValueData: """{app}\{#MyAppExeName}"",0"; Components: torrent_assoc
Root: HKCU; Subkey: "Software\DOPE\Capabilities\URLAssociations"; ValueType: string; ValueName: "magnet"; ValueData: "DOPE.Magnet"; Components: torrent_assoc
Root: HKCU; Subkey: "Software\DOPE\Capabilities\FileAssociations"; ValueType: string; ValueName: ".torrent"; ValueData: "DOPE.Torrent"; Components: torrent_assoc

Root: HKCU; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "{#MyAppName}"; ValueData: "Software\DOPE\Capabilities"; Components: torrent_assoc; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.torrent\OpenWithProgids"; ValueType: string; ValueName: "DOPE.Torrent"; ValueData: ""; Components: torrent_assoc; Flags: uninsdeletevalue

[Run]
; Write dynamic JSON manifests pointing to {app}\dope-msg-host.exe after files land
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File ""{app}\scripts\setup_browser_bridge.ps1"" -InstallDir ""{app}"" -ChromeWebStoreId ""{#DopeChromeWebStoreId}"""; Components: browser; Flags: runhidden waituntilterminated; StatusMsg: "Registering browser native messaging bridge..."
; Launch DOPE cleanly at end of interactive install
Filename: "{app}\{#MyAppExeName}"; Description: "Launch {#MyAppName}"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: files; Name: "{app}\extension\com.dope.download_manager.json"
Type: files; Name: "{app}\extension\com.dope.download_manager.firefox.json"
Type: dirifempty; Name: "{app}\extension"
Type: dirifempty; Name: "{app}\scripts"
Type: dirifempty; Name: "{app}"

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: string;
  ResultCode: Integer;
begin
  if CurUninstallStep = usUninstall then
  begin
    // Ensure running DOPE processes exit cleanly before files are removed
    Exec('taskkill.exe', '/F /IM dope.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    Exec('taskkill.exe', '/F /IM dope-msg-host.exe', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  end
  else if CurUninstallStep = usPostUninstall then
  begin
    DataDir := ExpandConstant('{userappdata}\DOPE');
    // Only prompt on interactive uninstall (silent uninstall preserves user history safely)
    if (not UninstallSilent) and DirExists(DataDir) then
    begin
      if MsgBox('Do you also want to remove your saved DOPE settings and transfer history?' + #13#10 +
                '(Your downloaded files will NOT be deleted.)', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
      begin
        DelTree(DataDir, True, True, True);
      end;
    end;
  end;
end;
