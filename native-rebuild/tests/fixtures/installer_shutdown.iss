[Setup]
AppId=SilluneInstallerShutdownIsolatedVerification
AppName=Sillune Installer Shutdown Verification
AppVersion=1
DefaultDirName={tmp}\SilluneInstallerShutdownVerification
PrivilegesRequired=lowest
Uninstallable=no
CreateUninstallRegKey=no
DisableProgramGroupPage=yes
CloseApplications=no
RestartApplications=no
OutputDir={#OutputDir}
OutputBaseFilename=installer-shutdown-verification
Compression=lzma2

[Files]
Source: "{#ShutdownHelperFile}"; DestDir: "{tmp}"; DestName: "SilluneSetupShutdown.exe"; Flags: dontcopy
Source: "{#ReplacementFile}"; DestDir: "{app}"; DestName: "SilluneShell.exe"; Flags: ignoreversion

[Code]
#include ShutdownCode
