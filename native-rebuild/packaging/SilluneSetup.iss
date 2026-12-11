#ifndef SourceDir
#error SourceDir must be supplied by package-original-pages.ps1
#endif
#ifndef OutputDir
#error OutputDir must be supplied by package-original-pages.ps1
#endif
#ifndef OutputBaseFilename
#define OutputBaseFilename "SilluneSetup-1.1.11"
#endif
#ifndef IconFile
#error IconFile must be supplied by package-original-pages.ps1
#endif
#ifndef ShutdownHelperFile
#error ShutdownHelperFile must be supplied by package-original-pages.ps1
#endif
#ifndef WebView2BootstrapperUrl
#define WebView2BootstrapperUrl "https://go.microsoft.com/fwlink/p/?LinkId=2124703"
#endif
#ifndef UiIntegrityChecksFile
#error UiIntegrityChecksFile must be supplied by package-original-pages.ps1
#endif
#if FileExists(SourceDir + "\notification-identity\Sillune.NotificationIdentity.msix")
  #ifndef NotificationIdentityPackageSha256
    #error Signed notification identity must have its packaging-verified hash
  #endif
  #if Len(NotificationIdentityPackageSha256) != 64
    #error Invalid signed notification identity package hash
  #endif
  #define SignedNotificationIdentity
#endif

[Setup]
#ifdef SilluneCodeSigning
SignTool=SilluneSign
SignedUninstaller=yes
SignedUninstallerDir={#SignedUninstallerDirectory}
SignToolRetryCount=1
#endif
AppId={{8B29B016-65A4-4F35-8F0A-F6D7B9C10101}
AppName=Sillune
AppVersion=1.1.11
AppPublisher=Sillune
AppPublisherURL=https://lumedesktop.com/
AppSupportURL=https://lumedesktop.com/
AppUpdatesURL=https://lumedesktop.com/
DefaultDirName=D:\sillune
UsePreviousAppDir=yes
UsePreviousTasks=yes
UninstallLogMode=overwrite
DefaultGroupName=Sillune
DisableProgramGroupPage=yes
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseFilename}
SetupIconFile={#IconFile}
UninstallDisplayIcon={app}\SilluneShell.exe
Compression=lzma2/ultra64
SolidCompression=yes
#ifdef SilluneParallelCompression
; Quick packages only: the stream is cut into 192 MB blocks that are compressed
; side by side. Each block thread needs several hundred megabytes at this level,
; more than the 32-bit compiler can address, so the compressor runs in its own
; 64-bit process.
LZMANumBlockThreads=3
LZMABlockSize=196608
LZMAUseSeparateProcess=yes
#endif
WizardStyle=modern
ArchitecturesAllowed={#ArchitecturesAllowed}
PrivilegesRequired=admin
DisableDirPage=no
DirExistsWarning=no
CloseApplications=no
RestartApplications=no
LanguageDetectionMethod=uilanguage
ShowLanguageDialog=yes
VersionInfoVersion=1.1.11
VersionInfoCompany=Sillune
VersionInfoDescription=Sillune Setup
VersionInfoProductName=Sillune
VersionInfoProductVersion=1.1.11

[Languages]
Name: "chinesesimp"; MessagesFile: "{#SourcePath}\installer-languages\ChineseSimplified.isl"

[Dirs]
; Downloaded wallpapers live beside the program. Sillune runs as the signed-in user,
; so that user must be able to write here; uninstalling keeps the library.
Name: "{app}\Wallpapers"; Permissions: users-modify; Flags: uninsneveruninstall
; Account, to-dos, music library and settings live here by default. Same rule:
; the signed-in user writes it and an uninstall keeps it.
Name: "{app}\Data"; Permissions: users-modify; Flags: uninsneveruninstall

[Files]
Source: "{#ShutdownHelperFile}"; DestDir: "{tmp}"; DestName: "SilluneSetupShutdown.exe"; Flags: dontcopy
Source: "{#SourceDir}\SilluneLauncher.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneShell.exe"; DestDir: "{app}"; Flags: ignoreversion
#if DirExists(SourceDir + "\notification-identity")
; A signed identity is registered for the original user before launch.
Source: "{#SourceDir}\notification-identity\*"; DestDir: "{app}\notification-identity"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if DirExists(SourceDir + "\Assets")
; Sparse application logos are looked up relative to the installation root.
Source: "{#SourceDir}\Assets\Square44x44Logo.png"; DestDir: "{app}\Assets"; Flags: ignoreversion
Source: "{#SourceDir}\Assets\Square150x150Logo.png"; DestDir: "{app}\Assets"; Flags: ignoreversion
Source: "{#SourceDir}\Assets\StoreLogo.png"; DestDir: "{app}\Assets"; Flags: ignoreversion
#endif
#if FileExists(SourceDir + "\SilluneGlass.dll")
Source: "{#SourceDir}\SilluneGlass.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneGlass.NOTICE"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "{#SourceDir}\SilluneMusicHost.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\music-runtime.json"; DestDir: "{app}"; Flags: ignoreversion
#if DirExists(SourceDir + "\music-runtime")
Source: "{#SourceDir}\music-runtime\*"; DestDir: "{app}\music-runtime"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
Source: "{#SourceDir}\SilluneIconHost.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneMinimizeHost32.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneMinimizeHost64.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneMinimizeHook32.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneMinimizeHook64.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneMinimize.NOTICE.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\SilluneMinimize.SOURCES.md"; DestDir: "{app}"; Flags: ignoreversion
#if FileExists(SourceDir + "\wallpaper-runtime\mpv.exe")
Source: "{#SourceDir}\wallpaper-runtime\mpv.exe"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion
Source: "{#SourceDir}\wallpaper-runtime\d3dcompiler_43.dll"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion
Source: "{#SourceDir}\wallpaper-runtime\sillune-mpv-stream.dll"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion
Source: "{#SourceDir}\wallpaper-runtime\VALIDATION-ONLY.txt"; DestDir: "{app}\wallpaper-runtime"; Flags: ignoreversion
#endif
; On-demand player descriptor; the archive itself is published beside the
; music runtime. Older validation packages keep the bundled directory above.
#if FileExists(SourceDir + "\wallpaper-runtime.json")
Source: "{#SourceDir}\wallpaper-runtime.json"; DestDir: "{app}"; Flags: ignoreversion
#endif
; On-demand WinUI framework descriptor; the appx archive is published with the
; other runtime archives and fetched only when the machine lacks the packages.
#if FileExists(SourceDir + "\taskbar-frameworks.json")
Source: "{#SourceDir}\taskbar-frameworks.json"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "{#SourceDir}\taskbar-runtime\*"; DestDir: "{app}\taskbar-runtime"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SourceDir}\AcceptanceNotes.txt"; DestDir: "{app}"; Flags: ignoreversion
#if FileExists(SourceDir + "\WidgetUI-LICENSE.txt")
Source: "{#SourceDir}\WidgetUI-LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\WidgetUI-SOURCES.md"; DestDir: "{app}"; Flags: ignoreversion
#endif
#if DirExists(SourceDir + "\licenses")
Source: "{#SourceDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
#if FileExists(SourceDir + "\WebView2Loader.dll")
Source: "{#SourceDir}\WebView2Loader.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\WebView2-LICENSE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\WebView2-NOTICE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\ui\*"; DestDir: "{app}\ui"; Flags: ignoreversion recursesubdirs createallsubdirs
; The recovery tree is generated at install time from this one copy.
; ssPostInstall is too late for the silent-update Run entry.
Source: "{#SourceDir}\ui-integrity.stamp"; DestDir: "{app}"; Flags: ignoreversion; AfterInstall: PrepareInstalledSillune
#endif

[Tasks]
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加快捷方式："

[InstallDelete]
; 在线音乐运行时整体替换：先删掉旧目录再解出新文件，避免更名前的
; LumeMusicProviderHost.exe 与上一版遗留文件长期占用安装目录。
; 首次下载的运行时位于用户数据目录，不受影响，仍会被复用。
Type: filesandordirs; Name: "{app}\music-runtime"
; Older installers bundled an unaudited validation player. Remove it on
; upgrade; the current build downloads the reviewed archive on first use.
Type: filesandordirs; Name: "{app}\wallpaper-runtime"
; 更名前版本的可执行文件与 DLL 不再被新版本引用。升级流程已先关闭这些进程，
; 这里清掉同目录内的旧名残留，避免新旧两套二进制并存。
Type: files; Name: "{app}\LumeShell.exe"
Type: files; Name: "{app}\LumeLauncher.exe"
Type: files; Name: "{app}\LumeMusicHost.exe"
Type: files; Name: "{app}\LumeIconHost.exe"
Type: files; Name: "{app}\LumeMinimizeHost32.exe"
Type: files; Name: "{app}\LumeMinimizeHost64.exe"
Type: files; Name: "{app}\LumeMinimizeHook32.dll"
Type: files; Name: "{app}\LumeMinimizeHook64.dll"
Type: files; Name: "{app}\LumeGlass.dll"
Type: files; Name: "{app}\LumeGlass.NOTICE"
Type: files; Name: "{app}\wallpaper-runtime\lume-mpv-stream.dll"
Type: files; Name: "{app}\taskbar-runtime\x64\LumeTaskbarCore.exe"
Type: files; Name: "{app}\taskbar-runtime\arm64\LumeTaskbarCore.exe"
; 旧版本内置的 WinUI 框架包改为按需下载，升级时清掉内嵌副本。
Type: filesandordirs; Name: "{app}\taskbar-runtime\x64\frameworks"
Type: filesandordirs; Name: "{app}\taskbar-runtime\arm64\frameworks"

[UninstallDelete]
; Hook DLLs moved aside during an update while another process still had them loaded.
Type: files; Name: "{app}\SilluneMinimizeHook*.dll.*.old"

[Icons]
Name: "{group}\Sillune"; Filename: "{app}\SilluneShell.exe"; WorkingDir: "{app}"; IconFilename: "{app}\SilluneShell.exe"
Name: "{autodesktop}\Sillune"; Filename: "{app}\SilluneShell.exe"; WorkingDir: "{app}"; IconFilename: "{app}\SilluneShell.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\SilluneShell.exe"; Description: "运行 Sillune"; Flags: postinstall nowait skipifsilent; Check: IsVerifiedSilluneStart
Filename: "{app}\SilluneShell.exe"; Flags: nowait skipifnotsilent runasoriginaluser; Check: IsVerifiedSilluneUpdate

[Code]
function IsSilluneUpdate: Boolean;
begin
  { Older releases pass /LUMEUPDATE while self-updating; keep accepting it. }
  Result := (ExpandConstant('{param:SILLUNEUPDATE|0}') = '1') or
    (ExpandConstant('{param:LUMEUPDATE|0}') = '1');
end;

function IsVerifiedSilluneUpdate: Boolean; forward;
function IsVerifiedSilluneStart: Boolean; forward;

#include "installer_shutdown.iss"
#include "installer_ui_integrity.iss"

var InstallPreparedForLaunch: Boolean;

function IsVerifiedSilluneStart: Boolean;
begin
  Result := UiWasVerified and InstallPreparedForLaunch;
end;

function IsVerifiedSilluneUpdate: Boolean;
begin
  Result := IsSilluneUpdate and IsVerifiedSilluneStart;
end;

procedure RegisterSignedNotificationIdentity;
var
  PackageFile: String;
  ResultCode: Integer;
begin
  #ifdef SignedNotificationIdentity
  PackageFile := ExpandConstant('{app}\notification-identity\Sillune.NotificationIdentity.msix');
  if CompareText(GetSHA256OfFile(PackageFile), '{#NotificationIdentityPackageSha256}') <> 0 then
    RaiseException('通知身份安装文件校验失败，Sillune 尚未启动。请重新下载安装包。');
  Log('Registering the verified signed notification identity as the original user before Shell launch.');
  if not ExecAsOriginalUser(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
    '-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "' +
    ExpandConstant('{app}\notification-identity\Register-NotificationIdentity.ps1') +
    '" -IdentityPackagePath "' + PackageFile + '" -InstallDirectory "' + ExpandConstant('{app}') + '" -CloseRunningSillune',
    ExpandConstant('{app}'), SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    Log('Notification identity registration could not start (Windows error ' + IntToStr(ResultCode) + '). Continuing with desktop fallback.');
    Exit;
  end;
  Log('Signed notification identity registration result: ' + IntToStr(ResultCode));
  if ResultCode <> 0 then
  begin
    Log('Notification identity unavailable. Continuing with desktop fallback. See %LOCALAPPDATA%\Sillune\Logs\notification-identity-install.log for registration details.');
    Exit;
  end;
  Log('notification-identity=signed-auto-registration; original-user registration completed before launch.');
  #else
  Log('notification-identity=metadata-only-not-user-ready; no signed package, registration skipped, desktop fallback retained.');
  #endif
end;

procedure RemoveLegacyStartup;
var
  RunCommand: String;
  ResultCode: Integer;
begin
  { The pre-rename release used the "Lume" Run value and task name. Remove them
    only when the Run value still points at this installation's old executable. }
  if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Lume', RunCommand) then
  begin
    if CompareText(RunCommand, '"' + ExpandConstant('{app}\LumeShell.exe') + '" --tray-only') = 0 then
      RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Lume');
  end;
  Exec(ExpandConstant('{sys}\schtasks.exe'),
    '/Delete /TN "Lume Startup (' + GetUserNameString + ')" /F', '', SW_HIDE,
    ewWaitUntilTerminated, ResultCode);
end;

procedure PrepareInstalledSillune;
begin
  InstallPreparedForLaunch := False;
  RemoveLegacyStartup;
  VerifyAllInstalledUi;
  RegisterSignedNotificationIdentity;
  InstallPreparedForLaunch := True;
end;

{ 旧版本注册过 lume:// 登录协议；当前版本不再使用，仅在确认归属本安装目录时清理。 }
procedure RemoveOwnedLoginProtocol(RootKey: Integer);
var
  ProtocolCommand: String;
  ExpectedProtocolCommand: String;
begin
  ExpectedProtocolCommand := '"' + ExpandConstant('{app}\SilluneShell.exe') + '" --login-callback "%1"';
  if RegQueryStringValue(RootKey, 'Software\Classes\lume\shell\open\command', '', ProtocolCommand) then
  begin
    if CompareText(ProtocolCommand, ExpectedProtocolCommand) = 0 then
      RegDeleteKeyIncludingSubkeys(RootKey, 'Software\Classes\lume');
  end;
end;

function WebView2RuntimeVersion(RootKey: Integer; const Key: String): String;
begin
  if not RegQueryStringValue(RootKey, Key, 'pv', Result) then
    Result := '';
  if Result = '0.0.0.0' then
    Result := '';
end;

function HasWebView2Runtime: Boolean;
begin
  // Setup is elevated: HKCU can belong to a different administrator account.
  // Require the machine-wide runtime that is also available to the launch user.
  Result := (WebView2RuntimeVersion(HKLM,
      'SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}') <> '');
end;

procedure EnsureWebView2Runtime;
var
  ResultCode: Integer;
  Attempts: Integer;
begin
  if HasWebView2Runtime then
    exit;
  try
    // The Evergreen bootstrapper is itself a small downloader, so it is fetched
    // only when the machine has no runtime instead of being embedded.
    DownloadTemporaryFile('{#WebView2BootstrapperUrl}', 'MicrosoftEdgeWebView2Setup.exe', '', nil);
  except
    RaiseException('WebView2 Runtime 下载失败：' + GetExceptionMessage + '。请检查网络后重试。');
  end;
  ResultCode := -1;
  if (not Exec(ExpandConstant('{tmp}\MicrosoftEdgeWebView2Setup.exe'),
      '/silent /install', '', SW_HIDE, ewWaitUntilTerminated, ResultCode)) or (ResultCode <> 0) then
    RaiseException('WebView2 Runtime 安装失败（错误码 ' + IntToStr(ResultCode) + '）。请检查网络后重试，或先安装 Microsoft Edge WebView2 Runtime。');
  for Attempts := 1 to 60 do
  begin
    if HasWebView2Runtime then
      exit;
    Sleep(500);
  end;
  RaiseException('WebView2 Runtime 安装失败：未检测到有效版本。请检查网络后重试，或先安装 Microsoft Edge WebView2 Runtime。');
end;

<event('PrepareToInstall')>
function PrepareWebView2Runtime(var NeedsRestart: Boolean): String;
begin
  Result := '';
  try
    EnsureWebView2Runtime;
  except
    Result := GetExceptionMessage;
    Log(Result);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  RunCommand: String;
  ResultCode: Integer;
begin
  if CurUninstallStep = usUninstall then
  begin
    { Remove only the current user's identity with this exact external location.
      The script preserves registrations belonging to other installs/users. }
    if FileExists(ExpandConstant('{app}\notification-identity\Remove-NotificationIdentity.ps1')) then
    begin
      if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
        '-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "' +
        ExpandConstant('{app}\notification-identity\Remove-NotificationIdentity.ps1') +
        '" -InstallDirectory "' + ExpandConstant('{app}') + '"', '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
        Log('Unable to launch optional notification identity cleanup.')
      else if ResultCode <> 0 then
        Log('Optional notification identity cleanup did not complete; preserved unmatched registrations.');
    end;
    RemoveOwnedLoginProtocol(HKLM);
    RemoveOwnedLoginProtocol(HKCU);
    if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Sillune', RunCommand) then
    begin
      if CompareText(RunCommand, '"' + ExpandConstant('{app}\SilluneShell.exe') + '" --tray-only') = 0 then
        RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Sillune');
    end;
    { The logon task Sillune keeps beside the Run entry (startup_task.cpp). }
    Exec(ExpandConstant('{sys}\schtasks.exe'),
      '/Delete /TN "Sillune Startup (' + GetUserNameString + ')" /F', '', SW_HIDE,
      ewWaitUntilTerminated, ResultCode);
    { Remove entries left by the pre-rename release when they still point here. }
    if RegQueryStringValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Lume', RunCommand) then
    begin
      if CompareText(RunCommand, '"' + ExpandConstant('{app}\LumeShell.exe') + '" --tray-only') = 0 then
        RegDeleteValue(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Lume');
    end;
    Exec(ExpandConstant('{sys}\schtasks.exe'),
      '/Delete /TN "Lume Startup (' + GetUserNameString + ')" /F', '', SW_HIDE,
      ewWaitUntilTerminated, ResultCode);
  end;
end;
