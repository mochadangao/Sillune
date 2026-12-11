param(
    [switch]$IncludeWallpaperValidationRuntime,
    [string]$WallpaperRuntimeRoot = '',
    [string]$MusicRuntimeRoot = '',
    # Online delivery by default: the installer carries only music-runtime.json;
    # pass -BundledMusicRuntime:$true for an offline package with the runtime.
    [switch]$BundledMusicRuntime = $false,
    # Directory that serves the runtime archive. Empty uses the official CDN;
    # a self-hosted repository passes e.g. http://10.0.0.5:9099/sillune/static/package.
    [string]$MusicRuntimeBaseUrl = '',
    # Same, for the on-demand wallpaper player archive. Empty follows
    # -MusicRuntimeBaseUrl, then the official CDN.
    [string]$WallpaperRuntimeBaseUrl = '',
    # x64 packages target AMD/Intel; arm64 packages target native ARM64 and
    # carry only the matching taskbar runtime.
    [ValidateSet('x64', 'arm64')][string]$TargetArchitecture = 'x64',
    [switch]$WallpaperValidationOnly,
    [switch]$AllowDirtySource,
    [ValidateSet('Quick', 'Incremental', 'Full')][string]$VerificationMode = 'Incremental',
    # Local quick packages may skip screen-composition probes that flake on a
    # busy or headless desktop. Skipped probes are recorded as such and this
    # must not be used for a release build. Matches probe names, not modes.
    [string[]]$SkipAcceptanceProbes = @(),
    [string]$OutputDirectory = 'H:\refactor\project',
    [string]$NotificationIdentityPackage = '',
    [string]$CertificateThumbprint = '',
    [ValidateSet('CurrentUser','LocalMachine')][string]$CertificateStoreLocation = 'CurrentUser',
    [uri]$TimestampUrl,
    [string]$SignToolPath = '',
    [string]$MakeAppxPath = ''
)
$ErrorActionPreference = 'Stop'
# powershell -File passes "a,b" as one literal string, so split it here to keep
# both the comma form and the array form usable.
$SkipAcceptanceProbes = @($SkipAcceptanceProbes | ForEach-Object { $_ -split ',' } |
    ForEach-Object { $_.Trim() } | Where-Object { $_ })
# Keep CMake's localized /showIncludes detection and Ninja's output in sync.
[Console]::InputEncoding = [Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
. (Join-Path $PSScriptRoot 'package-verification-cache.ps1')
. (Join-Path $repoRoot 'native-rebuild\tools\signing\Signing-Common.ps1')
$codeSigningEnabled = -not [string]::IsNullOrWhiteSpace($CertificateThumbprint)
$codeSigningContext = $null
if ($codeSigningEnabled) {
    if (-not $TimestampUrl) { throw 'Code signing requires -TimestampUrl <RFC3161 endpoint>.' }
    if ($NotificationIdentityPackage) { throw 'Choose automatic certificate signing or an externally signed NotificationIdentityPackage, not both.' }
    $codeSigningContext = New-SilluneCodeSigningContext -CertificateThumbprint $CertificateThumbprint `
        -CertificateStoreLocation $CertificateStoreLocation -TimestampUrl $TimestampUrl -SignToolPath $SignToolPath
} elseif ($PSBoundParameters.ContainsKey('CertificateThumbprint') -or $PSBoundParameters.ContainsKey('TimestampUrl') -or $PSBoundParameters.ContainsKey('CertificateStoreLocation') -or
        $PSBoundParameters.ContainsKey('SignToolPath') -or $PSBoundParameters.ContainsKey('MakeAppxPath')) {
    throw 'Signing options require -CertificateThumbprint; no signing option is silently ignored.'
}
$codeSigningRecords = [Collections.Generic.List[object]]::new()
$totalWatch = [Diagnostics.Stopwatch]::StartNew()
$phaseWatch = [Diagnostics.Stopwatch]::StartNew()
$phaseTimings = [Collections.Generic.List[object]]::new()
function Complete-PackagePhase {
    param([string]$Name)
    $phaseTimings.Add([ordered]@{phase=$Name; seconds=[math]::Round($phaseWatch.Elapsed.TotalSeconds, 3)})
    $phaseWatch.Restart()
}
# Windows PowerShell 5.1 on this build host can return $null from the first
# ProcessStartInfo.EnvironmentVariables access; the next access may return a
# partial dictionary. Seed every current variable explicitly, but only once
# per ProcessStartInfo, so a later probe-specific value cannot reset the clean
# probe PATH back to the developer machine's PATH.
function Initialize-ProbeEnvironment {
    param([System.Diagnostics.ProcessStartInfo]$Info)
    $null = $Info.EnvironmentVariables
    foreach ($key in [Environment]::GetEnvironmentVariables().Keys) {
        $Info.EnvironmentVariables[[string]$key] = [string][Environment]::GetEnvironmentVariable([string]$key)
    }
}
function Set-ProbeEnvironment {
    param([System.Diagnostics.ProcessStartInfo]$Info, [string]$Name, [string]$Value)
    if (-not $Info.PSObject.Properties['SilluneEnvironmentSeeded']) {
        Initialize-ProbeEnvironment $Info
        Add-Member -InputObject $Info -NotePropertyName SilluneEnvironmentSeeded -NotePropertyValue $true -Force
    }
    $Info.EnvironmentVariables[$Name] = $Value
}
& (Join-Path $PSScriptRoot 'webview-runtime-packaging-test.ps1') -RepositoryRoot $repoRoot
& (Join-Path $PSScriptRoot 'wallpaper-runtime-packaging-test.ps1') -RepositoryRoot $repoRoot
& (Join-Path $PSScriptRoot 'notification-identity-packaging-test.ps1') -RepositoryRoot $repoRoot
$releaseRoot = Join-Path $repoRoot 'build-artifacts\native-rebuild\release'
$packageRoot = Join-Path $repoRoot ('build-artifacts\native-rebuild\package-original-pages\' + [DateTime]::Now.ToString('yyyyMMdd-HHmmss-fff'))
$stage = Join-Path $packageRoot 'stage'
$outputRoot = Join-Path $packageRoot 'output'
$extractRoot = Join-Path $packageRoot 'extracted'
$outputName = 'SilluneSetup-1.1.11-' + $TargetArchitecture + '.exe'
$output = Join-Path $OutputDirectory $outputName
# SILLUNE_ISCC / SILLUNE_INNOUNP select other installs of Inno Setup 6 and innounp.
# The pre-rename LUME_* names remain supported for existing build environments.
$iscc = if ($env:SILLUNE_ISCC) { $env:SILLUNE_ISCC } elseif ($env:LUME_ISCC) { $env:LUME_ISCC } else { Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe' }
$innounp = if ($env:SILLUNE_INNOUNP) { $env:SILLUNE_INNOUNP } elseif ($env:LUME_INNOUNP) { $env:LUME_INNOUNP } else { Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages\JurgenRathlev.innounp_Microsoft.Winget.Source_8wekyb3d8bbwe\innounp.exe' }
foreach ($path in @($iscc, $innounp)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing packaging input: $path" }
}
$commit = & git -C $repoRoot rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw 'Unable to resolve packaging commit' }
$dirty = & git -C $repoRoot status --porcelain
if ($LASTEXITCODE -ne 0) { throw 'Unable to inspect packaging source state' }
if ($dirty -and -not $AllowDirtySource) { throw 'Commit reviewed source changes before packaging, or pass -AllowDirtySource for a local acceptance package' }
$sourceDescription = if ($dirty) {
    "$commit + uncommitted working-tree changes"
} else {
    $commit
}
if ($WallpaperValidationOnly -and -not $IncludeWallpaperValidationRuntime) {
    Write-Warning 'Wallpaper player is not bundled; the package will download it on first use.'
}
# Bind the shipped products and statically linked probes to this clean checkout.
# A passing probe alone cannot prove an older SilluneShell.exe contains the change.
New-Item -ItemType Directory -Force -Path $packageRoot | Out-Null
$configureLog = Join-Path $packageRoot 'release-configure.log'
$buildLog = Join-Path $packageRoot 'release-build.log'
$identityReuseVersion = ''
if ($NotificationIdentityPackage) {
    # Inspect only a signed, bounded sparse identity and validate every expected
    # capability/asset through the existing checks after CMake configuration.
    . (Join-Path $repoRoot 'native-rebuild\packaging\notification-identity\Identity-Common.ps1')
    $identityReusePath = (Resolve-Path -LiteralPath $NotificationIdentityPackage).Path
    if ((Get-AuthenticodeSignature -LiteralPath $identityReusePath).Status -ne 'Valid') { throw 'Reused notification identity signature is not valid.' }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $identityReuseArchive = [IO.Compression.ZipFile]::OpenRead($identityReusePath)
    try {
        $identityReuseEntries = @($identityReuseArchive.Entries | Where-Object { $_.FullName -ceq 'AppxManifest.xml' })
        if ($identityReuseEntries.Count -ne 1 -or $identityReuseEntries[0].Length -gt 65536) { throw 'Invalid reused identity manifest.' }
        $identityReuseStream = $identityReuseEntries[0].Open()
        try { $identityReuseManifest = Read-SilluneIdentityXml $identityReuseStream } finally { $identityReuseStream.Dispose() }
        $identityReuseVersion = [string]$identityReuseManifest.Package.Identity.Version
        if ($identityReuseVersion -notmatch '^\d+\.\d+\.\d+\.\d+$') { throw 'Invalid reused identity version.' }
    } finally { $identityReuseArchive.Dispose() }
}
$identityReuseArgument = '-DSILLUNE_NOTIFICATION_IDENTITY_REUSE_VERSION=' + $identityReuseVersion
if ($codeSigningEnabled) {
    $signingCMakeCache = Join-Path $packageRoot 'signing-publisher.cmake'
    Write-SilluneSigningCMakeCache -Context $codeSigningContext -Path $signingCMakeCache
    & cmake --preset windows-release -S (Join-Path $repoRoot 'native-rebuild') -C $signingCMakeCache $identityReuseArgument *> $configureLog
} else {
    & cmake --preset windows-release -S (Join-Path $repoRoot 'native-rebuild') $identityReuseArgument *> $configureLog
}
if ($LASTEXITCODE -ne 0) { Get-Content -LiteralPath $configureLog -Tail 50; throw 'Release configure failed before packaging' }
Complete-PackagePhase 'configure-and-prerequisites'
& cmake --build $releaseRoot --parallel 5 *> $buildLog
if ($LASTEXITCODE -ne 0) { Get-Content -LiteralPath $buildLog -Tail 60; throw 'Release build failed before packaging' }
Complete-PackagePhase 'release-build'
if ($codeSigningEnabled) {
    # Sign only Sillune-owned products, after all linking and before staging or
    # payload hashes. Dependency/probe bytes remain untouched.
    $productSigningLog = Join-Path $packageRoot 'signing-products.log'
    try {
        & {
            foreach ($relative in (Get-SilluneOwnedSigningFiles)) {
                $record = Invoke-SilluneCodeSignFile -Path (Join-Path $releaseRoot $relative) -Context $codeSigningContext
                Add-Member -InputObject $record -NotePropertyName role -NotePropertyValue 'owned-product'
                Add-Member -InputObject $record -NotePropertyName relativePath -NotePropertyValue $relative
                $codeSigningRecords.Add($record)
            }
        } *> $productSigningLog
    } catch { Get-Content -LiteralPath $productSigningLog -Tail 25; throw }
    $NotificationIdentityPackage = Join-Path $packageRoot 'Sillune.NotificationIdentity.msix'
    $identitySigningArguments = @{
        IdentityDirectory = Join-Path $releaseRoot 'notification-identity'
        OutputPath = $NotificationIdentityPackage
        CertificateThumbprint = $codeSigningContext.Thumbprint
        CertificateStoreLocation = $codeSigningContext.CertificateStoreLocation
        TimestampUrl = $codeSigningContext.TimestampUrl
        SignToolPath = $codeSigningContext.SignToolPath
    }
    if ($MakeAppxPath) { $identitySigningArguments.MakeAppxPath = $MakeAppxPath }
    $identitySigningLog = Join-Path $packageRoot 'signing-notification-identity.log'
    try {
        & (Join-Path $repoRoot 'native-rebuild\packaging\notification-identity\Build-NotificationIdentityPackage.ps1') @identitySigningArguments *> $identitySigningLog
        $record = Assert-SilluneSignedFile -Path $NotificationIdentityPackage -Context $codeSigningContext
        Add-Member -InputObject $record -NotePropertyName role -NotePropertyValue 'notification-identity'
        Add-Member -InputObject $record -NotePropertyName relativePath -NotePropertyValue 'notification-identity/Sillune.NotificationIdentity.msix'
        $codeSigningRecords.Add($record)
    } catch { Get-Content -LiteralPath $identitySigningLog -Tail 25; throw }
    Complete-PackagePhase 'product-and-identity-signing'
}
foreach ($path in @((Join-Path $releaseRoot 'ui\index.html'), (Join-Path $releaseRoot 'sillune-webview-page-window-test.exe'))) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing built packaging input: $path" }
}
# This x86 test binary is only used by interactive acceptance. The shipped
# x86 hosts/hooks already come from the normal Release build; do not rebuild
# a separate verification-only tree on every isolated acceptance package.
$animationTools = $null
if (-not $WallpaperValidationOnly) {
    do {
        $animationTools = Join-Path $repoRoot ('build-artifacts\av-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    } while (Test-Path -LiteralPath $animationTools)
    $animationTools | Set-Content -LiteralPath (Join-Path $packageRoot 'minimize-verification-path.txt') -Encoding utf8
    & (Join-Path $repoRoot 'native-rebuild/platform/windows/minimize_animation/build-minimize-hosts.ps1') `
        -OutputDirectory $animationTools -Architecture 32 -IncludeVerification
}
Complete-PackagePhase 'interactive-animation-build'
$licenseRoot = Join-Path $repoRoot 'native-rebuild\licenses'
$licenses = @('dr-flac-LICENSE.txt', 'dr-flac-SOURCES.md', 'lunar-javascript-LICENSE.txt', 'lunar-javascript-SOURCES.md', 'nlohmann-json-LICENSE.txt', 'nlohmann-json-SOURCES.md',
  'opencc-data-LICENSE.txt', 'opencc-data-SOURCES.md', 'opencc-js-LICENSE.txt', 'opencc-js-THIRD_PARTY_LICENSES.md')
$musicOnlineNotices = [ordered]@{
    'ONLINE_PROVENANCE.md' = 'native-rebuild/platform/windows/music_providers/ONLINE_PROVENANCE.md'
    'Folia-AGPL-3.0.txt' = 'native-rebuild/ui/music-visualizers/vendor/licenses/Folia-AGPL-3.0.txt'
    'Folia-NOTICE.md' = 'native-rebuild/ui/music-visualizers/vendor/licenses/Folia-NOTICE.md'
    'FOLIA-PLAYBACK-SOURCES.md' = 'native-rebuild/platform/windows/music_providers/FOLIA-PLAYBACK-SOURCES.md'
    'NETEASE-API-LICENSE.txt' = 'native-rebuild/platform/windows/music_providers/NETEASE-API-LICENSE.txt'
    'miniz-LICENSE.txt' = 'native-rebuild/vendor/miniz/LICENSE'
    'miniz-SOURCES.md' = 'native-rebuild/vendor/miniz/SOURCES.md'
}
$settingsAccountProbes = @(
  'sillune-todo-sheet-native-test', 'sillune-control-center-native-test',
  'sillune-ui-integrity-test',
  'sillune-material-capture-retirement-test',
  'sillune-material-presentation-recovery-test',
  'sillune-mpv-process-controller-test',
  'sillune-interface-scale-window-test',
  'sillune-window-layer-policy-test', 'sillune-widget-display-restore-test',
  'sillune-application-tray-menu-test',
  'sillune-dynamic-island-test', 'sillune-desktop-dynamic-island-test', 'sillune-island-shape-mask-test',
  'sillune-island-almanac-test',
  'sillune-island-animation-updates-test',
  'sillune-island-content-motion-test',
  'sillune-today-todo-session-test', 'sillune-desktop-today-todo-test',
  'sillune-dock-context-menu-test',
  'sillune-desktop-dock-settings-test',
  'sillune-dock-interaction-test',
  'sillune-dock-snapshot-cache-test',
  'sillune-dock-reflection-test',
  'sillune-wallpaper-session-test',
  'sillune-spectrum-capture-test',
  'sillune-taskbar-controller-test', 'sillune-taskbar-store-test', 'sillune-taskbar-runtime-test', 'sillune-taskbar-session-test',
  'sillune-taskbar-payload-test', 'sillune-taskbar-frameworks-test',
  'sillune-taskbar-visibility-test', 'sillune-taskbar-port-test',
  'sillune-diagnostic-report-test',
  'sillune-organizer-desktop-test', 'sillune-organizer-icons-test', 'sillune-organizer-model-test', 'sillune-organizer-drop-target-test', 'sillune-organizer-collapse-test',
  'sillune-organizer-motion-test', 'sillune-widget-menu-native-test',
  'sillune-dock-application-layer-test',
  'sillune-launchpad-collection-test',
  'sillune-diagnostics-collector-test',
  'sillune-application-settings-protocol-test', 'sillune-application-settings-service-test',
  'sillune-application-settings-update-test', 'sillune-application-settings-file-test', 'sillune-application-settings-session-test',
  'sillune-shell-activation-test', 'sillune-webview-application-commands-test',
  'sillune-material-capture-permission-test', 'sillune-material-capture-permission-session-test',
  'sillune-desktop-service-lifecycle-test', 'sillune-music-library-coordinator-test',
  'sillune-island-media-adapter-test', 'sillune-diagnostic-job-session-test',
  'sillune-notes-material-selection-test', 'sillune-music-material-menu-test',
  'sillune-desktop-island-notifications-test', 'sillune-island-notification-audio-test', 'sillune-external-lyrics-test'
)
$installerProbes = @('sillune-installer-shutdown-test')
$musicProbes = @(
  'sillune-music-model-test', 'sillune-music-cache-test', 'sillune-music-provider-test',
  'sillune-music-local-files-test', 'sillune-music-host-protocol-test', 'sillune-music-host-runtime-test',
  'sillune-music-audio-engine-test', 'sillune-music-http-stream-test', 'sillune-music-host-client-test', 'sillune-music-host-integration-test',
  'sillune-music-session-test', 'sillune-music-lyrics-test', 'sillune-music-preferences-test',
  'sillune-desktop-music-preferences-test', 'sillune-music-background-session-test',
  'sillune-music-auth-account-test', 'sillune-music-auth-http-test', 'sillune-music-auth-credentials-test',
  'sillune-music-auth-netease_account-test', 'sillune-music-auth-qq_account-test', 'sillune-music-auth-kugou_account-test',
  'sillune-desktop-music-account-test', 'sillune-music-system-fonts-test',
  'sillune-music-font-assets-test', 'sillune-music-webview-resources-test',
  'sillune-music-library-test', 'sillune-music-library_session-test', 'sillune-music-library_worker-test',
  'sillune-music-library_protocol-test', 'sillune-music-metadata-test', 'sillune-desktop-music-library-test',
  'sillune-music-online_lyrics-test', 'sillune-music-online_provider-test', 'sillune-music-online_session-test',
  'sillune-music-provider_credential_lease-test', 'sillune-music-desktop_controls-test', 'sillune-music-desktop_session-test'
)
$updateProbes = @(
  'sillune-application-settings-update-observer-test', 'sillune-application-settings-installer-test', 'sillune-update-notification-policy-test',
  'sillune-update-notification-session-test', 'sillune-update-presenter-test', 'sillune-desktop-update-notification-test'
)
$acceptanceProbes = @(
  'sillune-reminder-ledger-test', 'sillune-local_reminder_runtime-test', 'sillune-reminder_presenter-test',
  'sillune-todo-session-test', 'sillune-desktop-reminder-test', 'sillune-native-material-test', 'sillune-material-shader-test',
  'sillune-material-capture-compatibility-test',
  'sillune-calendar-todo-editor-test', 'sillune-calendar-todo-material-test', 'sillune-calendar-todo-render-test',
  'sillune-native-calendar-window-test', 'sillune-native-widget-window-test', 'sillune-native-clock-window-test', 'sillune-widget-layer-stress-test',
  'sillune-weather-session-test', 'sillune-weather-view-test', 'sillune-almanac-session-test', 'sillune-performance-session-test', 'sillune-spectrum-session-test',
  'sillune-organizer-session-test', 'sillune-organizer-icons-test', 'sillune-organizer-icon-host-test',
  'sillune-organizer-interaction-test',
  'sillune-desktop-icons-runtime-test', 'sillune-desktop-icons-session-test',
  'sillune-taskbar-runtime-test', 'sillune-taskbar-session-test',
  'sillune-minimize-animation-test', 'sillune-minimize-animation-runtime-test', 'sillune-minimize-animation-session-test',
  'sillune-desktop-taskbar-test', 'minimize-runtime-test32'
  # sillune-desktop-minimize-test drives the minimize card, hidden for now; restore
  # it here and in CMakeLists.txt with options.minimizeVisible.
)
foreach ($name in $licenses) {
    if (-not (Test-Path -LiteralPath (Join-Path $licenseRoot $name) -PathType Leaf)) { throw "Missing license: $name" }
}
foreach ($relative in $musicOnlineNotices.Values) {
    if (-not (Test-Path -LiteralPath (Join-Path $repoRoot $relative) -PathType Leaf)) {
        throw "Missing native music online provenance or license: $relative"
    }
}
$probeManifestPath = Join-Path $releaseRoot 'acceptance-probes-Release.json'
$probeManifest = Get-Content -LiteralPath $probeManifestPath -Raw | ConvertFrom-Json
Copy-Item -LiteralPath $probeManifestPath -Destination (Join-Path $packageRoot 'acceptance-probes-Release.json')
$probeSources = @{}
foreach ($name in (@('sillune-webview-page-window-test', 'sillune-organizer-icon-fixture') + $settingsAccountProbes + $installerProbes + $updateProbes + $acceptanceProbes + $musicProbes)) {
    if ($name -eq 'minimize-runtime-test32') {
        if ($WallpaperValidationOnly) { continue }
        $source = Join-Path $animationTools 'minimize-runtime-test32.exe'
        $expectedRoot = $animationTools
    } else {
        $property = $probeManifest.PSObject.Properties[$name]
        if (-not $property) { throw "Acceptance target missing from current CMake manifest: $name" }
        $source = [string]$property.Value
        $expectedRoot = $releaseRoot
    }
    $source = [IO.Path]::GetFullPath($source)
    $rootPrefix = [IO.Path]::GetFullPath($expectedRoot).TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    if (-not $source.StartsWith($rootPrefix, [StringComparison]::OrdinalIgnoreCase) -or
        -not (Test-Path -LiteralPath $source -PathType Leaf)) {
        throw "Missing or out-of-checkout acceptance target: $name ($source)"
    }
    $probeSources[$name] = $source
}
$probeSources.GetEnumerator() | Sort-Object Name | ForEach-Object {
    [ordered]@{ target = $_.Name; source = $_.Value; sha256 = (Get-FileHash -LiteralPath $_.Value -Algorithm SHA256).Hash }
} | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath (Join-Path $packageRoot 'acceptance-probe-hashes.json') -Encoding utf8
$probeHashes = @{}
foreach ($entry in (Get-Content -LiteralPath (Join-Path $packageRoot 'acceptance-probe-hashes.json') -Raw | ConvertFrom-Json)) {
    $probeHashes[$entry.target] = $entry.sha256
}
New-Item -ItemType Directory -Force -Path $stage, $outputRoot, $extractRoot, (Split-Path $output -Parent) | Out-Null
$products = @('SilluneLauncher.exe', 'SilluneShell.exe', 'SilluneMusicHost.exe', 'SilluneIconHost.exe', 'SilluneGlass.dll', 'SilluneGlass.NOTICE',
  'WebView2Loader.dll', 'WebView2-LICENSE.txt', 'WebView2-NOTICE.txt',
  'SilluneMinimizeHost32.exe', 'SilluneMinimizeHost64.exe', 'SilluneMinimizeHook32.dll', 'SilluneMinimizeHook64.dll',
  'SilluneMinimize.NOTICE.md', 'SilluneMinimize.SOURCES.md')
foreach ($name in $products) {
    Copy-Item -LiteralPath (Join-Path $releaseRoot $name) -Destination (Join-Path $stage $name)
}
$musicRuntimeSource = Join-Path $repoRoot 'native-rebuild\music-runtime'
$musicRuntimeStage = Join-Path $stage 'music-runtime'
$musicRuntimeVerifier = Join-Path $repoRoot 'native-rebuild\tools\verify-folia-runtime.cjs'
$musicRuntimeNode = (Get-Command node.exe -ErrorAction Stop).Source
$musicRuntimeCache = Join-Path $repoRoot 'build-artifacts\native-rebuild\music-runtime-cache'
# Windows PowerShell promotes a native command's stderr to a terminating error
# while ErrorActionPreference is Stop. A stale runtime stage is reported exactly
# that way, so capture the output and decide from the exit code instead.
function Invoke-MusicRuntimeVerifier {
    param([string]$Verifier, [string]$Source, [string]$Target, [string]$Output, [string[]]$Extra = @())
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { & $musicRuntimeNode $Verifier $Source $Target @Extra *> $Output }
    finally { $ErrorActionPreference = $previous }
}
if ($MusicRuntimeRoot) {
    $MusicRuntimeRoot = (Resolve-Path -LiteralPath $MusicRuntimeRoot).Path
    # Validate both all payload bytes and the current source/bundle inputs before
    # reusing a stage; a matching version string alone cannot authorize reuse.
    Invoke-MusicRuntimeVerifier $musicRuntimeVerifier $musicRuntimeSource $MusicRuntimeRoot (Join-Path $packageRoot 'music-runtime-reuse-verification.json')
    if ($LASTEXITCODE -ne 0) { Get-Content -LiteralPath (Join-Path $packageRoot 'music-runtime-reuse-verification.json') -Tail 25; throw 'Reused music runtime is stale or invalid.' }
} else {
    # The runtime changes only with its sources or its lock file, so one built
    # stage is kept between packages. The verifier checks every payload byte
    # against the current inputs; a stage it no longer accepts is rebuilt.
    $MusicRuntimeRoot = Join-Path $musicRuntimeCache 'stage'
    $musicRuntimeReused = $false
    if (Test-Path -LiteralPath $MusicRuntimeRoot -PathType Container) {
        Invoke-MusicRuntimeVerifier $musicRuntimeVerifier $musicRuntimeSource $MusicRuntimeRoot (Join-Path $packageRoot 'music-runtime-reuse-verification.json')
        $musicRuntimeReused = $LASTEXITCODE -eq 0
        if (-not $musicRuntimeReused) { Remove-Item -LiteralPath $MusicRuntimeRoot -Recurse -Force }
    }
    if (-not $musicRuntimeReused) {
        & (Join-Path $repoRoot 'native-rebuild\tools\build-folia-runtime.ps1') -Destination $MusicRuntimeRoot `
            -NodePath $musicRuntimeNode -LogDirectory (Join-Path $packageRoot 'music-runtime-build')
    }
}
Invoke-MusicRuntimeVerifier $musicRuntimeVerifier $musicRuntimeSource $MusicRuntimeRoot (Join-Path $packageRoot 'music-runtime-verification.json')
if ($LASTEXITCODE -ne 0) { Get-Content -LiteralPath (Join-Path $packageRoot 'music-runtime-verification.json') -Tail 25; throw 'Staged music runtime verification failed.' }
$musicRuntimeVerification = Get-Content -LiteralPath (Join-Path $packageRoot 'music-runtime-verification.json') -Raw | ConvertFrom-Json
# A bundled package only needs the descriptor of the download archive. Kept in
# one place, the archive of an unchanged runtime is checked and reused instead
# of being compressed again for every package.
$musicRuntimeOutput = if ($BundledMusicRuntime) { Join-Path $musicRuntimeCache 'download' } else { $OutputDirectory }
$musicRuntimeBase = @{}
if ($MusicRuntimeBaseUrl) { $musicRuntimeBase.PackageBaseUrl = $MusicRuntimeBaseUrl }
$musicRuntimeDownload = & (Join-Path $repoRoot 'native-rebuild\tools\package-folia-runtime.ps1') `
    -RuntimeRoot $MusicRuntimeRoot -OutputDirectory $musicRuntimeOutput -NodePath $musicRuntimeNode @musicRuntimeBase
Copy-Item -LiteralPath $musicRuntimeDownload.descriptorPath -Destination (Join-Path $stage 'music-runtime.json')
if ($BundledMusicRuntime) {
    # Thousands of small files: copied on several threads, then verified below.
    & robocopy.exe $MusicRuntimeRoot $musicRuntimeStage /E /MT:16 /R:1 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "Bundled music runtime copy failed (robocopy $LASTEXITCODE)." }
    Invoke-MusicRuntimeVerifier $musicRuntimeVerifier $musicRuntimeSource $musicRuntimeStage (Join-Path $packageRoot 'music-runtime-bundled-verification.json') @((Join-Path $stage 'music-runtime.json'))
    if ($LASTEXITCODE -ne 0) { throw 'Bundled music runtime copy verification failed.' }
    $musicRuntimeMode = 'bundled'
    $musicRuntimeDeliveryNote = '安装包已包含在线音乐运行环境。'
    $musicRuntimeDownloadBytes = 0
} else {
    $musicRuntimeMode = 'first-use-download'
    $musicRuntimeDeliveryNote = '在线音乐运行环境将在首次使用时下载一次。'
    $musicRuntimeDownloadBytes = $musicRuntimeDownload.size
}
$musicRuntimeDownload | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $packageRoot 'music-runtime-download-artifact.json') -Encoding utf8
$notificationIdentityRoot = Join-Path $releaseRoot 'notification-identity'
$notificationIdentityEnabled = Select-String -LiteralPath (Join-Path $releaseRoot 'CMakeCache.txt') -Pattern '^SILLUNE_NOTIFICATION_IDENTITY:BOOL=ON$' -Quiet
$notificationIdentityMode = 'metadata-only-not-user-ready'
$notificationIdentityPackageHash = $null
if ($notificationIdentityEnabled) {
    $identityFiles = @('AppxManifest.xml', 'identity-config.json', 'README.md', 'Identity-Common.ps1',
        'Register-NotificationIdentity.ps1', 'Remove-NotificationIdentity.ps1',
        'Assets\Square44x44Logo.png', 'Assets\Square150x150Logo.png', 'Assets\StoreLogo.png')
    foreach ($relative in $identityFiles) {
        $identitySource = Join-Path $notificationIdentityRoot $relative
        if (-not (Test-Path -LiteralPath $identitySource -PathType Leaf)) { throw "Missing optional identity payload: $relative" }
        $identityDestination = Join-Path $stage ('notification-identity\' + $relative)
        New-Item -ItemType Directory -Force -Path (Split-Path $identityDestination -Parent) | Out-Null
        Copy-Item -LiteralPath $identitySource -Destination $identityDestination
    }
    # AppInfo/taskbar visual assets of the sparse identity resolve relative to
    # ExternalLocation, even though its manifest is in notification-identity.
    . (Join-Path $notificationIdentityRoot 'Identity-Common.ps1')
    $identityManifestStream = [IO.File]::OpenRead((Join-Path $notificationIdentityRoot 'AppxManifest.xml'))
    try { $identityManifest = Read-SilluneIdentityXml $identityManifestStream } finally { $identityManifestStream.Dispose() }
    Copy-SilluneIdentityExternalAssets $identityManifest $notificationIdentityRoot $stage
}
if ($NotificationIdentityPackage) {
    if (-not $notificationIdentityEnabled) { throw 'Signed notification identity requires SILLUNE_NOTIFICATION_IDENTITY=ON in the compiled Shell.' }
    . (Join-Path $notificationIdentityRoot 'Identity-Common.ps1')
    $compiledIdentityConfig = Get-Content -LiteralPath (Join-Path $notificationIdentityRoot 'identity-config.json') -Raw | ConvertFrom-Json
    $validatedIdentityPackage = Assert-SilluneSignedIdentityPackage $NotificationIdentityPackage $compiledIdentityConfig
    if ($identityReuseVersion -and $identityReuseManifest.OuterXml -cne $identityManifest.OuterXml) {
        throw 'Reused notification identity metadata differs from the compiled manifest; sign an updated identity instead.'
    }
    $stagedIdentityPackage = Join-Path $stage 'notification-identity\Sillune.NotificationIdentity.msix'
    Copy-Item -LiteralPath $validatedIdentityPackage -Destination $stagedIdentityPackage
    $notificationIdentityPackageHash = (Get-FileHash -LiteralPath $stagedIdentityPackage -Algorithm SHA256).Hash
    if ($notificationIdentityPackageHash -ne (Get-FileHash -LiteralPath $validatedIdentityPackage -Algorithm SHA256).Hash) {
        throw 'Signed notification identity package changed during staging.'
    }
    $notificationIdentityMode = 'signed-auto-registration'
} elseif (-not $WallpaperValidationOnly) {
    throw 'A user-ready notification installer requires -NotificationIdentityPackage <trusted signed MSIX>. Metadata-only output is limited to local validation mode.'
}
$webViewRuntimeManifestPath = Join-Path $repoRoot 'native-rebuild\packaging\webview2-runtime.json'
$webViewRuntime = Get-Content -LiteralPath $webViewRuntimeManifestPath -Raw | ConvertFrom-Json
if ($webViewRuntime.architecture -ne 'bootstrapper' -or
    $webViewRuntime.installerFile -ne 'MicrosoftEdgeWebView2Setup.exe' -or
    $webViewRuntime.url -notmatch '^https://go\.microsoft\.com/' -or
    $webViewRuntime.sha256 -notmatch '^[A-F0-9]{64}$') {
    throw 'Invalid WebView2 runtime provenance manifest'
}
# The Evergreen bootstrapper is fetched by the installer only when the target
# machine lacks a WebView2 runtime, so it is not embedded in the package.
$webViewBootstrapperUrl = $webViewRuntime.url
$runtimeRoot = if ($WallpaperRuntimeRoot) {
    [IO.Path]::GetFullPath($WallpaperRuntimeRoot)
} else {
    Join-Path $repoRoot 'build-artifacts\native-rebuild\wallpaper-runtime'
}
$allowedRuntimeRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot 'build-artifacts\native-rebuild\wallpaper-runtime')).TrimEnd('\', '/')
if (-not $runtimeRoot.Equals($allowedRuntimeRoot, [StringComparison]::OrdinalIgnoreCase) -and
    -not $runtimeRoot.StartsWith($allowedRuntimeRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Wallpaper runtime must remain under the repository validation directory: $runtimeRoot"
}
# Every on-demand archive keeps the same mirror root: a self-hosted repository
# passes one base URL for the wallpaper player and the taskbar frameworks.
$runtimeBase = if ($WallpaperRuntimeBaseUrl) { $WallpaperRuntimeBaseUrl } elseif ($MusicRuntimeBaseUrl) { $MusicRuntimeBaseUrl } else { 'https://static.lumedesktop.com/downloads' }
if ($IncludeWallpaperValidationRuntime) {
$runtimeExpectedHashes = @{
    'mpv.exe' = '3BA74E88277E76E830967BEA421E63492A43603F6950858B1217CC57C2D1A4E5'
    'd3dcompiler_43.dll' = '4B074A3976399DC735484F5D43D04B519B7BDEE8AC719D9AB8ED6BD4E6BE0345'
}
foreach ($runtimeFile in $runtimeExpectedHashes.Keys) {
    $runtimeSource = Join-Path $runtimeRoot $runtimeFile
    if (-not (Test-Path -LiteralPath $runtimeSource -PathType Leaf)) {
        throw "Missing validation wallpaper runtime input: $runtimeSource"
    }
    $runtimeHash = (Get-FileHash -LiteralPath $runtimeSource -Algorithm SHA256).Hash
    if ($runtimeHash -ne $runtimeExpectedHashes[$runtimeFile]) {
        throw "Unexpected validation wallpaper runtime hash: $runtimeFile ($runtimeHash)"
    }
    $runtimeDestination = Join-Path $stage ("wallpaper-runtime\$runtimeFile")
    New-Item -ItemType Directory -Force -Path (Split-Path $runtimeDestination -Parent) | Out-Null
    Copy-Item -LiteralPath $runtimeSource -Destination $runtimeDestination
}
# Sillune's own mpv plugin (built here) reads protected wallpapers over a named pipe.
Copy-Item -LiteralPath (Join-Path $releaseRoot 'sillune-mpv-stream.dll') -Destination (Join-Path $stage 'wallpaper-runtime\sillune-mpv-stream.dll')
$auditFiles = @('player-provenance.json', 'provenance-audit.json', 'REVIEW-HANDOFF.txt')
if (@($auditFiles | Where-Object { -not (Test-Path -LiteralPath (Join-Path $runtimeRoot $_) -PathType Leaf) }).Count -eq 0) {
    $auditRoot = Join-Path $packageRoot 'wallpaper-runtime-audit'
    New-Item -ItemType Directory -Force -Path $auditRoot | Out-Null
    foreach ($auditFile in $auditFiles) {
        Copy-Item -LiteralPath (Join-Path $runtimeRoot $auditFile) -Destination (Join-Path $auditRoot $auditFile)
    }
} else {
    Write-Warning 'Wallpaper runtime audit sidecars are unavailable; pinned payload hashes remain required and formal-release provenance remains pending.'
}
$runtimeHash = (Get-FileHash -LiteralPath (Join-Path $stage 'wallpaper-runtime\mpv.exe') -Algorithm SHA256).Hash
$runtimeNotice = @"
Sillune 壁纸本机验收运行时

本目录只用于本机功能验收，不代表正式商业发行载荷。
播放器来自原版只读目录的验证副本，完整 mpv/FFmpeg/libplacebo 构建来源和依赖许可仍在审计。
请在正式发行前完成来源、哈希、依赖和许可证核对。

mpv.exe SHA-256: $runtimeHash
"@
$runtimeNotice | Set-Content -LiteralPath (Join-Path $stage 'wallpaper-runtime\VALIDATION-ONLY.txt') -Encoding utf8
} else {
    # Release payload: the player is delivered on demand. Only its descriptor
    # ships in the installer; the archive is published beside the music runtime.
    $wallpaperPackage = & (Join-Path $repoRoot 'native-rebuild\tools\package-wallpaper-runtime.ps1') `
        -RuntimeRoot $runtimeRoot `
        -StreamDll (Join-Path $releaseRoot 'sillune-mpv-stream.dll') `
        -OutputDirectory $OutputDirectory `
        -PackageBaseUrl $runtimeBase
    Copy-Item -LiteralPath $wallpaperPackage.descriptorPath -Destination (Join-Path $stage 'wallpaper-runtime.json')
    if ($codeSigningEnabled) {
        throw 'Signing an on-demand wallpaper runtime is not implemented; sign the archive contents before enabling release signing.'
    }
}
# Keep the narrowly pinned taskbar dependency complete without copying a stale
# build directory or allowing extra executables into the installer.
$taskbarFiles = @('LICENSE.md', 'NOTICE.md', 'SOURCE.md', 'lume-taskbar-core.patch', 'settings.json', 'SHA256SUMS.txt',
    'MSVC-RUNTIME-LICENSE.docx', 'MSVC-RUNTIME-SOURCES.md', 'MSVC-RUNTIME-DEPENDENCIES.json',
    'FRAMEWORKS-SOURCES.md', 'WINUI-LICENSE.txt')
foreach ($architecture in @($TargetArchitecture)) {
    $architectureFiles = @('SilluneTaskbarCore.exe', 'ExplorerHooks.dll', 'ExplorerTAP.dll', 'ProgramLog.dll',
        'Xaml.dll', 'resources.pri', 'Assets/SplashScreen.jpeg', 'Assets/SplashScreen.scale-400.jpeg',
        'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll')
    if ($IncludeWallpaperValidationRuntime) {
        $architectureFiles += @('frameworks/VCLibs.appx', 'frameworks/Microsoft.UI.Xaml.2.8.appx')
    }
    foreach ($file in $architectureFiles) {
        $taskbarFiles += "$architecture/$file"
    }
    if ($architecture -eq 'x64') { $taskbarFiles += 'x64/vcruntime140_1.dll' }
}
foreach ($relative in $taskbarFiles) {
    $source = Join-Path $repoRoot ('native-rebuild/vendor/taskbar-runtime/2026.1/' + $relative)
    $builtFile = Join-Path $releaseRoot ('taskbar-runtime/' + $relative)
    if (-not (Test-Path -LiteralPath $builtFile -PathType Leaf) -or
        (Get-FileHash -LiteralPath $builtFile).Hash -ne (Get-FileHash -LiteralPath $source).Hash) {
        throw "Stale pinned taskbar payload: $relative"
    }
    $destination = Join-Path $stage ('taskbar-runtime/' + $relative)
    New-Item -ItemType Directory -Force -Path (Split-Path $destination -Parent) | Out-Null
    Copy-Item -LiteralPath $builtFile -Destination $destination
}
if (-not $IncludeWallpaperValidationRuntime) {
    # Release payload: the two WinUI framework packages are only needed on a
    # machine without a sufficient registered framework, so the taskbar
    # downloads them on demand instead of embedding 6.4 MB in every installer.
    $frameworksPackage = & (Join-Path $repoRoot 'native-rebuild\tools\package-taskbar-frameworks.ps1') `
        -Architecture $TargetArchitecture `
        -OutputDirectory $OutputDirectory `
        -PackageBaseUrl $runtimeBase
    Copy-Item -LiteralPath $frameworksPackage.descriptorPath -Destination (Join-Path $stage 'taskbar-frameworks.json')
    if ($codeSigningEnabled) {
        throw 'Signing an on-demand taskbar framework runtime is not implemented; sign the archive contents before enabling release signing.'
    }
}
# Use the build's UI manifest so packaging and Release share one resource policy.
$uiSource = Join-Path $repoRoot 'native-rebuild\ui'
$uiInstallChecks = [Collections.Generic.List[string]]::new()
$uiRecoveryCopies = [Collections.Generic.List[string]]::new()
foreach ($relative in Get-Content -LiteralPath (Join-Path $releaseRoot 'ui/payload-manifest.txt')) {
    if (-not $relative -or $relative -match '(^/|(^|/)\.\.(/|$)|:|\\)') { throw "Invalid UI manifest entry: $relative" }
    if ($relative -match '(^|/)(build-artifacts|test-results|playwright-report|coverage|\.cache|verification|evidence|tests|tools|node_modules)(/|$)') {
        throw "Development artifact must not enter the installer or recovery UI: $relative"
    }
    $sourceUi = Join-Path $uiSource $relative
    $builtUi = Join-Path $releaseRoot ('ui/' + $relative)
    if (-not (Test-Path -LiteralPath $builtUi -PathType Leaf) -or (Get-FileHash -LiteralPath $builtUi).Hash -ne (Get-FileHash -LiteralPath $sourceUi).Hash) { throw "Stale Release UI: $relative" }
    $destination = Join-Path $stage ('ui/' + $relative)
    New-Item -ItemType Directory -Force -Path (Split-Path $destination -Parent) | Out-Null
    Copy-Item -LiteralPath $builtUi -Destination $destination
    $expectedUiHash=(Get-FileHash -LiteralPath $builtUi -Algorithm SHA256).Hash.ToLowerInvariant()
    $pascalRelative=$relative.Replace('/', '\').Replace("'", "''")
    $uiInstallChecks.Add("  VerifyInstalledUiFile('ui\$pascalRelative', '$expectedUiHash');")
    # The recovery copy is produced at install time from this same tree; shipping
    # a byte-identical second copy doubled the largest non-player payload.
    $uiInstallChecks.Add("  VerifyInstalledUiFile('ui-recovery\$pascalRelative', '$expectedUiHash');")
    $uiRecoveryCopies.Add("  CopyInstalledUiFile('$pascalRelative');")
}
$uiRecoveryCopyFile=Join-Path $packageRoot 'ui-recovery-copy.iss'
$copyBuilder=[Text.StringBuilder]::new()
[void]$copyBuilder.AppendLine('procedure CopyInstalledUiFile(const RelativeName: String);')
[void]$copyBuilder.AppendLine('var')
[void]$copyBuilder.AppendLine('  SourceName, TargetName: String;')
[void]$copyBuilder.AppendLine('begin')
[void]$copyBuilder.AppendLine("  SourceName := ExpandConstant('{app}\ui\') + RelativeName;")
[void]$copyBuilder.AppendLine("  TargetName := ExpandConstant('{app}\ui-recovery\') + RelativeName;")
[void]$copyBuilder.AppendLine('  if not ForceDirectories(ExtractFileDir(TargetName)) then')
[void]$copyBuilder.AppendLine("    RaiseException('无法创建界面恢复目录：' + RelativeName);")
[void]$copyBuilder.AppendLine('  if not CopyFile(SourceName, TargetName, False) then')
[void]$copyBuilder.AppendLine("    RaiseException('无法生成界面恢复副本：' + RelativeName);")
[void]$copyBuilder.AppendLine('end;')
[void]$copyBuilder.AppendLine('')
[void]$copyBuilder.AppendLine('procedure CopyInstalledUiToRecovery;')
[void]$copyBuilder.AppendLine('begin')
[void]$copyBuilder.AppendLine('  { One shipped tree; the independent recovery copy is created here. }')
[void]$copyBuilder.AppendLine("  if DirExists(ExpandConstant('{app}\ui-recovery')) then")
[void]$copyBuilder.AppendLine("    DelTree(ExpandConstant('{app}\ui-recovery'), True, True, True);")
foreach ($copyCall in $uiRecoveryCopies) { [void]$copyBuilder.AppendLine($copyCall) }
[void]$copyBuilder.AppendLine('end;')
[IO.File]::WriteAllText($uiRecoveryCopyFile, $copyBuilder.ToString(), [Text.UTF8Encoding]::new($true))
$uiIntegrityChecksFile=Join-Path $packageRoot 'ui-integrity-checks.iss'
$uiInstallChecks | Set-Content -LiteralPath $uiIntegrityChecksFile -Encoding utf8
'Sillune UI integrity boundary' | Set-Content -LiteralPath (Join-Path $stage 'ui-integrity.stamp') -Encoding ascii
Copy-Item -LiteralPath (Join-Path $repoRoot 'native-rebuild\platform\windows\widget_ui\LICENSE') -Destination (Join-Path $stage 'WidgetUI-LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $repoRoot 'native-rebuild\platform\windows\widget_ui\SOURCES.md') -Destination (Join-Path $stage 'WidgetUI-SOURCES.md')
New-Item -ItemType Directory -Force -Path (Join-Path $stage 'licenses') | Out-Null
foreach ($name in $licenses) { Copy-Item -LiteralPath (Join-Path $licenseRoot $name) -Destination (Join-Path $stage ('licenses/' + $name)) }
$musicOnlineNoticeRoot = Join-Path $stage 'licenses/music-online'
New-Item -ItemType Directory -Force -Path $musicOnlineNoticeRoot | Out-Null
foreach ($entry in $musicOnlineNotices.GetEnumerator()) {
    Copy-Item -LiteralPath (Join-Path $repoRoot $entry.Value) -Destination (Join-Path $musicOnlineNoticeRoot $entry.Key)
}
Copy-Item -LiteralPath (Join-Path $repoRoot 'native-rebuild\packaging\AcceptanceNotes-seven-features.txt') -Destination (Join-Path $stage 'AcceptanceNotes.txt')
Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value ("`r`nSource: " + $sourceDescription) -Encoding utf8
Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value ("notification-identity=" + $notificationIdentityMode) -Encoding utf8
Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value ("music-runtime=folia-four-platforms; inventory-sha256=" + $musicRuntimeVerification.inventorySha256) -Encoding utf8
Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value ("music-runtime-delivery=" + $musicRuntimeMode + "; download-bytes=" + $musicRuntimeDownloadBytes) -Encoding utf8
Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value $musicRuntimeDeliveryNote -Encoding utf8
if ($codeSigningEnabled) {
    Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value ("code-signing=selected-certificate; publisher=" + $codeSigningContext.Subject) -Encoding utf8
}
if ($notificationIdentityPackageHash) {
    Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value ("notification-identity-package-sha256=" + $notificationIdentityPackageHash) -Encoding utf8
    Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value '安装器将在启动 Sillune 前，以原登录用户验证并注册受信签名的通知身份包；Windows 通知访问权限仍需用户主动选择。签名包存在不代表已完成实际安装、升级和各用户授权验收。' -Encoding utf8
} else {
    Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value '本包只有通知身份元数据，未携带受信签名 MSIX，不会自动注册身份。面向普通用户的即时通知部署尚未就绪；本机开发身份实测不能作为所有用户秒接收的证据。现有桌面接收路径继续作为后备。' -Encoding utf8
}
if ($WallpaperValidationOnly) {
    Add-Content -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Value @"

本包为音乐、设置、账号和壁纸本机验收模式。校验模式：$VerificationMode。每包重新检查完整解包、所有载荷哈希、播放器、WebView2 首屏/关闭、安装退出与真实磨砂和桌面层级；其他隔离回归可复用 24 小时内相同测试程序、运行依赖和环境的成功记录，具体执行/复用列表见打包记录 probe-results.json。Full 模式重新执行全部回归。
依赖当前桌面焦点、鼠标位置或系统窗口时序的组件交互探针本轮未执行，不能据此判断全部组件验收通过。
音乐采用固定 Folia 版本的网易云、QQ音乐、酷狗和汽水四个平台链路；原生界面/音频继续保留，协议运行时按需启动。运行时全部文件、生产依赖、来源和源码新鲜度已校验；真实账号登录、订阅歌曲、联网读写和播放仍待用户验收。
新增本地库、元数据/封面、队列恢复、音量/静音、真实音频分析，以及默认隐藏的原生桌面音乐组件和系统媒体控制。
桌面音乐包探针仅离屏或verification，不显示实际组件、不注册SMTC；在线包探针使用假传输，不执行匿名或真实账号联网探测。
本地图片缩略图及已授权当前目录条目的LUMEWP01到LUMEWP02转换已实现；旧库自动发现/清单导入、视频缩略图仍未完成。包内背景测试未传历史夹具，旧密文迁移专项跳过。
系统/导入字体、独立背景图库与原版底栏玻璃保留；Folia歌词协议已接入，真实歌词覆盖、T11歌词偏移UI、完整设置差异、最终视觉签收和整进程内存对比仍待验收。
在线原生协议来源和相关许可见licenses/music-online；携带文本不代表正式发行许可审查已经完成。
"@ -Encoding utf8
}
$iss = Join-Path $repoRoot 'native-rebuild\packaging\SilluneSetup.iss'
$icon = Join-Path $repoRoot 'native-rebuild\packaging\sillune.ico'
$shutdownHelper = Join-Path $releaseRoot 'SilluneSetupShutdown.exe'
Complete-PackagePhase 'stage-and-source-hashes'
$notificationIdentityHashArgument = if ($notificationIdentityPackageHash) { $notificationIdentityPackageHash } else { '' }
$isccArguments = @("/DSourceDir=$stage", "/DOutputDir=$outputRoot", "/DOutputBaseFilename=$([IO.Path]::GetFileNameWithoutExtension($outputName))",
    "/DIconFile=$icon", "/DShutdownHelperFile=$shutdownHelper", "/DWebView2BootstrapperUrl=$webViewBootstrapperUrl",
    "/DUiIntegrityChecksFile=$uiIntegrityChecksFile", "/DUiRecoveryCopyFile=$uiRecoveryCopyFile",
    "/DArchitecturesAllowed=$(if ($TargetArchitecture -eq 'arm64') { 'arm64' } else { 'x64' })",
    "/DNotificationIdentityPackageSha256=$notificationIdentityHashArgument")
# A build to try out is compressed in parallel blocks: a little larger, much
# sooner. The other modes keep the single solid stream.
if ($VerificationMode -eq 'Quick') { $isccArguments += '/DSilluneParallelCompression=1' }
if ($codeSigningEnabled) {
    $callbackEvidence = Join-Path $packageRoot 'signing-compiler-callbacks'
    $signedUninstallerDirectory = Join-Path $packageRoot 'signed-uninstallers'
    New-Item -ItemType Directory -Path $callbackEvidence, $signedUninstallerDirectory -Force | Out-Null
    $signingConfigurationPath = Join-Path $packageRoot 'signing-configuration.json'
    $signingConfiguration = [ordered]@{
        Thumbprint=$codeSigningContext.Thumbprint; Subject=$codeSigningContext.Subject
        CertificateStoreLocation=$codeSigningContext.CertificateStoreLocation
        TimestampUrl=$codeSigningContext.TimestampUrl; SignToolPath=$codeSigningContext.SignToolPath
        EvidenceDirectory=$callbackEvidence
    }
    $signingConfiguration | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath $signingConfigurationPath -Encoding utf8
    $signingPowerShell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    if (-not (Test-Path -LiteralPath $signingPowerShell -PathType Leaf)) { throw 'Windows PowerShell is required for the Inno signing callback.' }
    $innoSigningCommand = New-SilluneInnoSigningCommand -PowerShellPath $signingPowerShell `
        -HelperPath (Join-Path $repoRoot 'native-rebuild\tools\signing\Invoke-FileSigning.ps1')
    $isccArguments += @('/DSilluneCodeSigning=1', "/DSignedUninstallerDirectory=$signedUninstallerDirectory", ('/SSilluneSign=' + $innoSigningCommand))
}
$isccArguments += $iss
$previousSigningConfiguration = [Environment]::GetEnvironmentVariable('SILLUNE_SIGNING_CONFIGURATION', 'Process')
try {
    if ($codeSigningEnabled) { [Environment]::SetEnvironmentVariable('SILLUNE_SIGNING_CONFIGURATION', $signingConfigurationPath, 'Process') }
    & $iscc @isccArguments
    $compilerExitCode = $LASTEXITCODE
} finally {
    [Environment]::SetEnvironmentVariable('SILLUNE_SIGNING_CONFIGURATION', $previousSigningConfiguration, 'Process')
}
if ($compilerExitCode -ne 0) { throw "Inno compilation failed: $compilerExitCode" }
Complete-PackagePhase 'installer-compression'
$built = Join-Path $outputRoot $outputName
if ($codeSigningEnabled) {
    $record = Assert-SilluneSignedFile -Path $built -Context $codeSigningContext
    Add-Member -InputObject $record -NotePropertyName role -NotePropertyValue 'installer'
    Add-Member -InputObject $record -NotePropertyName relativePath -NotePropertyValue $outputName
    $codeSigningRecords.Add($record)
    $compilerSigningRecords = @(Get-ChildItem -LiteralPath $callbackEvidence -Filter '*.json' -File | ForEach-Object {
        Get-Content -LiteralPath $_.FullName -Raw | ConvertFrom-Json
    })
    $uninstallerPrefix = [IO.Path]::GetFullPath($signedUninstallerDirectory).TrimEnd('\','/') + [IO.Path]::DirectorySeparatorChar
    $uninstallerRecords = @($compilerSigningRecords | Where-Object {
        ([IO.Path]::GetFullPath([string]$_.path)).StartsWith($uninstallerPrefix, [StringComparison]::OrdinalIgnoreCase)
    })
    if ($uninstallerRecords.Count -eq 0) { throw 'Inno produced no retained, signed uninstaller template evidence.' }
    foreach ($uninstallerRecord in $uninstallerRecords) {
        $record = Assert-SilluneRetainedSigningRecord -Record $uninstallerRecord -Context $codeSigningContext -EvidenceDirectory $callbackEvidence
        Add-Member -InputObject $record -NotePropertyName role -NotePropertyValue 'uninstaller-template'
        Add-Member -InputObject $record -NotePropertyName compilerInputPath -NotePropertyValue $uninstallerRecord.path
        Add-Member -InputObject $record -NotePropertyName relativePath -NotePropertyValue ('signing-compiler-callbacks/' + [IO.Path]::GetFileName($record.path))
        $codeSigningRecords.Add($record)
    }
    Complete-PackagePhase 'installer-and-uninstaller-signature-verification'
}
# A full extraction already decodes and checks the compressed data. The old
# -t followed by -x decompressed the same archive twice. Keep extraction and
# the independent SHA-256 comparison of every extracted file.
& $innounp -x -q -b "-d$extractRoot" $built
if ($LASTEXITCODE -ne 0) { throw 'Installer extraction failed' }
Complete-PackagePhase 'installer-extraction'
$extractedShutdownHelper = Join-Path $extractRoot '{tmp}\SilluneSetupShutdown.exe'
if ((Get-FileHash -LiteralPath $shutdownHelper).Hash -ne (Get-FileHash -LiteralPath $extractedShutdownHelper).Hash) {
    throw 'Installer shutdown helper payload mismatch'
}
Get-FileHash -LiteralPath $shutdownHelper, $extractedShutdownHelper |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $packageRoot 'installer-shutdown-helper-hashes.json') -Encoding utf8
foreach ($file in Get-ChildItem -LiteralPath $stage -Recurse -File) {
    $relative = $file.FullName.Substring($stage.Length + 1)
    $payloadRoot = if ($relative -eq 'MicrosoftEdgeWebView2Setup.exe') { '{tmp}' } else { '{app}' }
    $payload = Join-Path $extractRoot "$payloadRoot\$relative"
    if ((Get-FileHash -LiteralPath $file.FullName).Hash -ne (Get-FileHash -LiteralPath $payload).Hash) { throw "Payload mismatch: $relative" }
}
$applicationStageFiles = @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Name -ne 'MicrosoftEdgeWebView2Setup.exe' })
if (@(Get-ChildItem -LiteralPath (Join-Path $extractRoot '{app}') -Recurse -File).Count -ne $applicationStageFiles.Count) { throw 'Unexpected file in installer application payload' }
Complete-PackagePhase 'all-payload-hashes'
if ($codeSigningEnabled) {
    # Verify the delivered copies themselves as well as the byte-for-byte chain.
    foreach ($relative in (Get-SilluneOwnedSigningFiles)) {
        $installedRelative = switch ($relative) {
            'SilluneSetupShutdown.exe' { '{tmp}/SilluneSetupShutdown.exe' }
            'sillune-mpv-stream.dll' { '{app}/wallpaper-runtime/sillune-mpv-stream.dll' }
            default { '{app}/' + $relative }
        }
        $record = Assert-SilluneSignedFile -Path (Join-Path $extractRoot $installedRelative) -Context $codeSigningContext
        Add-Member -InputObject $record -NotePropertyName role -NotePropertyValue 'extracted-owned-product'
        Add-Member -InputObject $record -NotePropertyName relativePath -NotePropertyValue $installedRelative
        $codeSigningRecords.Add($record)
    }
    $installedIdentityRelative = '{app}/notification-identity/Sillune.NotificationIdentity.msix'
    $record = Assert-SilluneSignedFile -Path (Join-Path $extractRoot $installedIdentityRelative) -Context $codeSigningContext
    Add-Member -InputObject $record -NotePropertyName role -NotePropertyValue 'extracted-notification-identity'
    Add-Member -InputObject $record -NotePropertyName relativePath -NotePropertyValue $installedIdentityRelative
    $codeSigningRecords.Add($record)
    [ordered]@{schemaVersion=1;subject=$codeSigningContext.Subject;thumbprint=$codeSigningContext.Thumbprint;
        timestampUrl=$codeSigningContext.TimestampUrl;products=@($codeSigningRecords.ToArray());compilerCallbacks=$compilerSigningRecords} |
        ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $packageRoot 'signing-evidence.json') -Encoding utf8
    Complete-PackagePhase 'extracted-product-and-identity-signature-verification'
}
if ($IncludeWallpaperValidationRuntime) {
    $runtimeProbe = Join-Path $extractRoot '{app}\wallpaper-runtime\mpv.exe'
    $runtimeInfo = [System.Diagnostics.ProcessStartInfo]::new()
    $runtimeInfo.FileName = $runtimeProbe
    $runtimeInfo.Arguments = '--no-config --version'
    $runtimeInfo.WorkingDirectory = Join-Path $extractRoot '{app}\wallpaper-runtime'
    $runtimeInfo.UseShellExecute = $false
    $runtimeInfo.CreateNoWindow = $true
    $runtimeInfo.RedirectStandardOutput = $true
    $runtimeInfo.RedirectStandardError = $true
    Set-ProbeEnvironment $runtimeInfo 'PATH' "$env:SystemRoot\System32;$env:SystemRoot"
    $runtimeProcess = [System.Diagnostics.Process]::Start($runtimeInfo)
    try {
        $runtimeStdout = $runtimeProcess.StandardOutput.ReadToEndAsync()
        $runtimeStderr = $runtimeProcess.StandardError.ReadToEndAsync()
        if (-not $runtimeProcess.WaitForExit(20000)) {
            $runtimeProcess.Kill()
            $runtimeProcess.WaitForExit()
            throw 'Packaged wallpaper runtime probe timed out'
        }
        ($runtimeStdout.GetAwaiter().GetResult() + $runtimeStderr.GetAwaiter().GetResult()) |
            Set-Content -LiteralPath (Join-Path $packageRoot 'clean-path-wallpaper-runtime.txt') -Encoding utf8
        if ($runtimeProcess.ExitCode -ne 0) { throw 'Packaged wallpaper runtime probe failed' }
    } finally { $runtimeProcess.Dispose() }
}
Complete-PackagePhase 'wallpaper-runtime-smoke'
# Test executable is copied only to the verification extraction, never to the installer.
Copy-Item -LiteralPath $probeSources['sillune-organizer-icon-fixture'] -Destination (Join-Path $extractRoot '{app}\sillune-organizer-icon-fixture.exe')
$probe = Join-Path $extractRoot '{app}\sillune-webview-page-window-test.exe'
Copy-Item -LiteralPath $probeSources['sillune-webview-page-window-test'] -Destination $probe
$info = [System.Diagnostics.ProcessStartInfo]::new()
$info.FileName = $probe
$info.Arguments = ''
$info.WorkingDirectory = Join-Path $extractRoot '{app}'
$info.UseShellExecute = $false
$info.CreateNoWindow = $true
$info.RedirectStandardOutput = $true
$info.RedirectStandardError = $true
Set-ProbeEnvironment $info 'PATH' "$env:SystemRoot\System32;$env:SystemRoot"
$pageDiagnostics = Join-Path $packageRoot 'webview-page-artifacts'
New-Item -ItemType Directory -Force -Path $pageDiagnostics | Out-Null
Set-ProbeEnvironment $info 'SILLUNE_CORNER_DIAGNOSTICS' $pageDiagnostics
$process = [System.Diagnostics.Process]::Start($info)
try {
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    if (-not $process.WaitForExit(25000)) {
        $process.Kill(); $process.WaitForExit()
        throw 'Packaged WebView2 first-homepage and composed-corner probe timed out'
    }
    $probeOutput = $stdout.GetAwaiter().GetResult() + $stderr.GetAwaiter().GetResult()
    $probeOutput | Set-Content -LiteralPath (Join-Path $packageRoot 'clean-path-page-test.txt') -Encoding utf8
    if ($process.ExitCode -ne 0) { throw "Packaged WebView2 page failed: $probeOutput" }
} finally {
    $process.Dispose()
    $info.Arguments = ''
    $info.EnvironmentVariables.Remove('SILLUNE_CORNER_DIAGNOSTICS')
}
Complete-PackagePhase 'webview-startup-smoke'
$acceptanceRuns = @($settingsAccountProbes | ForEach-Object {
    [pscustomobject]@{name=$_; mode=$(if($_ -eq 'sillune-wallpaper-session-test'){'download-admission-only'}
        elseif($_ -eq 'sillune-mpv-process-controller-test'){'startup-visibility-only'}else{''})}
})
# Keep online probes on fake transports, desktop controls offscreen, and desktop
# composition in verification mode. Live/SMTC smoke switches are never automatic.
$acceptanceRuns += @($musicProbes | ForEach-Object { [pscustomobject]@{name=$_; mode=''} })
$acceptanceRuns += @($installerProbes | ForEach-Object { [pscustomobject]@{name=$_; mode=''} })
$acceptanceRuns += @($updateProbes | ForEach-Object { [pscustomobject]@{name=$_; mode=''} })
$acceptanceRuns += [pscustomobject]@{name='sillune-update-presenter-test'; mode='real-material'}
$acceptanceRuns += [pscustomobject]@{name='sillune-widget-layer-stress-test'; mode=''}
$acceptanceRuns += [pscustomobject]@{name='sillune-material-capture-compatibility-test'; mode=''}
# Exercise the extracted DLL even in the compact wallpaper-validation package.
# Listing it as alwaysRun alone cannot include a probe omitted from this list.
$acceptanceRuns += [pscustomobject]@{name='sillune-native-material-test'; mode=''}
$acceptanceRuns += [pscustomobject]@{name='sillune-desktop-icons-session-test'; mode='persistence-only'}
$acceptanceRuns += [pscustomobject]@{name='sillune-organizer-session-test'; mode='large-collection'}
if (-not $WallpaperValidationOnly) {
    $acceptanceRuns += @($acceptanceProbes | Where-Object { $_ -notin @('sillune-widget-layer-stress-test', 'sillune-material-capture-compatibility-test', 'sillune-native-material-test') } | ForEach-Object { [pscustomobject]@{name=$_; mode=''} })
    $acceptanceRuns += [pscustomobject]@{name='sillune-native-widget-window-test'; mode='snap-system-release'}
    $acceptanceRuns += [pscustomobject]@{name='sillune-organizer-session-test'; mode='editor-material'}
    foreach ($name in @('sillune-minimize-animation-runtime-test', 'minimize-runtime-test32')) {
        foreach ($mode in @('initialization-regression', 'shutdown-regression')) {
            $acceptanceRuns += [pscustomobject]@{name=$name; mode=$mode}
        }
    }
}
$cacheRoot = Join-Path $repoRoot 'build-artifacts\native-rebuild\package-verification-cache'
$environment = [ordered]@{
    os = [Environment]::OSVersion.Version.ToString()
    user = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    runtime = [Environment]::Version.ToString()
    webview = (Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}' -ErrorAction SilentlyContinue).pv
    graphics = @(Get-CimInstance Win32_VideoController -ErrorAction Stop | Select-Object Name, DriverVersion)
    fonts = @(foreach ($folder in @((Join-Path $env:SystemRoot 'Fonts'), (Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Fonts'))) {
        if (Test-Path -LiteralPath $folder) {
            Get-ChildItem -LiteralPath $folder -File | Sort-Object Name | Select-Object FullName, Length, LastWriteTimeUtc
        }
    })
}
$policyHash = Get-PackageTextHash ((Get-FileHash -LiteralPath $PSCommandPath).Hash +
    (Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'package-verification-cache.ps1')).Hash + ($environment | ConvertTo-Json -Compress))
$uiRoot = Join-Path $stage 'ui'
$uiPrefix = [IO.Path]::GetFullPath($uiRoot).TrimEnd('\') + '\'
$runtimeFiles = @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object {
    -not $_.FullName.StartsWith($uiPrefix, [StringComparison]::OrdinalIgnoreCase) -and
    $_.Name -notin @('SilluneShell.exe', 'AcceptanceNotes.txt')
})
# SilluneShell code is statically linked into the desktop integration probes.
# Auxiliary executables and DLLs are external inputs and must invalidate them.
$runtimeHash = Get-PackageTextHash ((Get-PackageFileSetHash $stage $runtimeFiles) + '|' + $probeHashes['sillune-organizer-icon-fixture'])
$uiHash = Get-PackageFileSetHash $uiRoot @(Get-ChildItem -LiteralPath $uiRoot -Recurse -File)
$probeResults = [Collections.Generic.List[object]]::new()
$executedProbes = 0
$reusedProbes = 0
$skippedProbes = 0
foreach ($run in $acceptanceRuns) {
    $name = $run.name
    $logName = if ($run.mode) { "$name-$($run.mode)" } else { $name }
    if ($name -in $SkipAcceptanceProbes) {
        ++$skippedProbes
        $probeResults.Add([ordered]@{name=$logName; status='skipped-explicit'})
        continue
    }
    $probeWatch = [Diagnostics.Stopwatch]::StartNew()
    $context = Get-PackageProbeContext $name $runtimeHash $uiHash
    $cacheKey = Get-PackageTextHash ($policyHash + '|' + $probeHashes[$name] + '|' + $logName + '|' + $context)
    $cachePath = Join-Path $cacheRoot ($cacheKey + '.json')
    $alwaysRun = $name -in @('sillune-installer-shutdown-test', 'sillune-update-presenter-test',
        'sillune-todo-sheet-native-test', 'sillune-control-center-native-test',
        'sillune-ui-integrity-test',
        'sillune-interface-scale-window-test',
        'sillune-window-layer-policy-test', 'sillune-widget-display-restore-test',
        'sillune-application-tray-menu-test',
        'sillune-dynamic-island-test',
        'sillune-island-notification-audio-test',
        'sillune-external-lyrics-test',
        'sillune-widget-layer-stress-test', 'sillune-music-system-fonts-test',
        'sillune-taskbar-payload-test', 'sillune-taskbar-frameworks-test',
        'sillune-taskbar-controller-test', 'sillune-taskbar-visibility-test', 'sillune-taskbar-port-test',
        'sillune-taskbar-store-test', 'sillune-taskbar-session-test',
        'sillune-taskbar-runtime-test', 'sillune-diagnostic-report-test',
        'sillune-material-capture-compatibility-test', 'sillune-material-capture-retirement-test',
        'sillune-material-presentation-recovery-test', 'sillune-native-material-test', 'sillune-mpv-process-controller-test')
    # Quick: a build to try out. Packaging, unpack, payload hashes and the
    # install/update probes above still run; the isolated regressions do not.
    if ($VerificationMode -eq 'Quick' -and -not $alwaysRun) {
        ++$skippedProbes
        $probeResults.Add([ordered]@{name=$logName; status='skipped-quick'})
        continue
    }
    $cached = $null
    if ($VerificationMode -eq 'Quick') {
        # A pass from the last day counts again when nothing the probe reads
        # has changed: its own code, the auxiliary files and, as the probes
        # Quick runs work against the shipped pages, the UI. A second package
        # of the same build then only repeats what failed. The installer and
        # update probes test this very package and always run.
        $cacheKey = Get-PackageTextHash ($cacheKey + '|quick|' + $uiHash)
        $cachePath = Join-Path $cacheRoot ($cacheKey + '.json')
        if ($name -notin $installerProbes -and $name -notin $updateProbes -and $name -ne 'sillune-ui-integrity-test') {
            $cached = Get-PackageCachedPass $cachePath $cacheKey (Join-Path $repoRoot 'build-artifacts')
        }
    } elseif ($VerificationMode -eq 'Incremental' -and $WallpaperValidationOnly -and -not $alwaysRun) {
        $cached = Get-PackageCachedPass $cachePath $cacheKey (Join-Path $repoRoot 'build-artifacts')
    }
    if ($null -ne $cached) {
        ++$reusedProbes
        $probeResults.Add([ordered]@{name=$logName; status='reused'; key=$cacheKey;
            evidence=$cached.logPath; completedAtUtc=$cached.completedAtUtc; seconds=[math]::Round($probeWatch.Elapsed.TotalSeconds, 3)})
        continue
    }
    # A forced run that fails must invalidate an older success for this key.
    if (Test-Path -LiteralPath $cachePath -PathType Leaf) { Remove-Item -LiteralPath $cachePath -Force }
    $acceptanceProbe = Join-Path $extractRoot ('{app}\' + $name + '.exe')
    if ($name -eq 'sillune-update-presenter-test' -and -not $run.mode) {
        $fallbackRoot = Join-Path $packageRoot 'update-presenter-fallback'
        New-Item -ItemType Directory -Force -Path $fallbackRoot | Out-Null
        $acceptanceProbe = Join-Path $fallbackRoot ($name + '.exe')
    }
    Copy-Item -LiteralPath $probeSources[$name] -Destination $acceptanceProbe
    $info.FileName = $acceptanceProbe
    $info.Arguments = if ($name -eq 'sillune-native-material-test') {
        '"' + (Join-Path $extractRoot '{app}\SilluneGlass.dll') + '"'
    } elseif ($name -eq 'sillune-calendar-todo-material-test') {
        $materialArtifacts = Join-Path $packageRoot 'todo-material-artifacts'
        New-Item -ItemType Directory -Force -Path $materialArtifacts | Out-Null
        '"' + $materialArtifacts + '"'
    } elseif ($name -eq 'sillune-taskbar-payload-test') {
        # Each installer carries one architecture's core; verify that tree only.
        '"' + (Join-Path $extractRoot '{app}\taskbar-runtime') + '" ' + $TargetArchitecture
    } elseif ($name -eq 'minimize-runtime-test32') {
        '--payload-directory "' + (Join-Path $extractRoot '{app}') + '"'
    } elseif ($name -eq 'sillune-application-settings-file-test') {
        '"' + (Join-Path $packageRoot 'settings-fixtures') + '"'
    } elseif ($name -eq 'sillune-installer-shutdown-test') {
        '"' + $extractedShutdownHelper + '"'
    } elseif ($name -eq 'sillune-island-notification-audio-test') {
        '"' + (Join-Path $extractRoot '{app}\ui\assets\notifications\off-work-squidward.wav') + '"'
    } elseif ($name -eq 'sillune-music-host-integration-test') {
        '"' + (Join-Path $extractRoot '{app}\SilluneMusicHost.exe') + '"'
    } elseif ($name -eq 'sillune-music-desktop_controls-test') {
        '"' + (Join-Path $packageRoot 'music-desktop-artifacts') + '"'
    } elseif ($name -eq 'sillune-update-notification-session-test' -or $name -eq 'sillune-desktop-update-notification-test') {
        '"' + (Join-Path $packageRoot ($name + '-fixtures')) + '"'
    } else { '' }
    if ($run.mode -eq 'real-material') {
        $updateMaterialArtifacts = Join-Path $packageRoot 'update-material-artifacts'
        New-Item -ItemType Directory -Force -Path $updateMaterialArtifacts | Out-Null
        $info.Arguments = '--real-material "' + $updateMaterialArtifacts + '"'
    } elseif ($run.mode -eq 'initialization-regression') {
        $info.Arguments = '--initialization-regression'
    } elseif ($run.mode -eq 'shutdown-regression') {
        $info.Arguments = '--shutdown-regression ' + $info.Arguments
    } elseif ($run.mode -eq 'snap-system-release' -or $run.mode -eq 'editor-material' -or $run.mode -eq 'persistence-only' -or $run.mode -eq 'download-admission-only' -or $run.mode -eq 'large-collection' -or $run.mode -eq 'startup-visibility-only') {
        $info.Arguments = '--' + $run.mode
    }
    Set-ProbeEnvironment $info 'SILLUNE_CALENDAR_PROBE_OUTPUT' (Join-Path $packageRoot 'calendar-artifacts')
    Set-ProbeEnvironment $info 'SILLUNE_CALENDAR_TODO_PROBE_OUTPUT' (Join-Path $packageRoot 'calendar-todo-artifacts')
    Set-ProbeEnvironment $info 'SILLUNE_ORGANIZER_EDITOR_DIAGNOSTICS' (Join-Path $packageRoot 'organizer-editor-artifacts')
    $process = [System.Diagnostics.Process]::Start($info)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit(120000)) { $process.Kill(); $process.WaitForExit(); throw "Packaged $logName timed out" }
        $probeOutput = $stdout.GetAwaiter().GetResult() + $stderr.GetAwaiter().GetResult()
        $probeLog = Join-Path $packageRoot ("clean-path-$logName.txt")
        $probeOutput | Set-Content -LiteralPath $probeLog -Encoding utf8
        if ($process.ExitCode -ne 0) { throw "Packaged $logName failed (exit $($process.ExitCode)): $probeOutput" }
        ++$executedProbes
        Save-PackageCachedPass $cachePath $cacheKey $probeLog
        $probeResults.Add([ordered]@{name=$logName; status='executed'; key=$cacheKey;
            evidence=$probeLog; seconds=[math]::Round($probeWatch.Elapsed.TotalSeconds, 3)})
    } finally { $process.Dispose() }
}
$probeResults | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $packageRoot 'probe-results.json') -Encoding utf8
Complete-PackagePhase 'acceptance-probes'
$previousHash = $null
if (Test-Path -LiteralPath $output -PathType Leaf) {
    $previousHash = (Get-FileHash -LiteralPath $output -Algorithm SHA256).Hash
    $previous = Join-Path $packageRoot ('previous-' + $outputName)
    Copy-Item -LiteralPath $output -Destination $previous
    if ((Get-FileHash -LiteralPath $previous -Algorithm SHA256).Hash -ne $previousHash) { throw 'Previous installer backup verification failed' }
}
foreach ($suffix in @('.sha256.txt', '.验收说明.txt')) {
    if (Test-Path -LiteralPath ($output + $suffix) -PathType Leaf) {
        Copy-Item -LiteralPath ($output + $suffix) -Destination (Join-Path $packageRoot ('previous-' + $outputName + $suffix))
    }
}
# Prepare and verify on the destination volume, then replace the installer in
# one filesystem operation. Interrupted copying must not truncate the old EXE.
$pendingOutput = $output + '.pending-' + [guid]::NewGuid().ToString('N')
Copy-Item -LiteralPath $built -Destination $pendingOutput
if ((Get-FileHash -LiteralPath $pendingOutput -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $built -Algorithm SHA256).Hash) {
    throw 'Pending installer copy verification failed; existing installer was preserved'
}
if ($null -ne $previousHash) {
    if ((Get-FileHash -LiteralPath $output -Algorithm SHA256).Hash -ne $previousHash) { throw 'Installer changed during packaging; refusing to replace it' }
    # PowerShell can bind $null to an empty string for this string overload.
    # Use the already verified backup path explicitly and verify it again.
    [IO.File]::Replace($pendingOutput, $output, $previous)
    if ((Get-FileHash -LiteralPath $previous -Algorithm SHA256).Hash -ne $previousHash) { throw 'Replaced installer backup hash mismatch' }
} else {
    [IO.File]::Move($pendingOutput, $output)
}
$hash = (Get-FileHash -LiteralPath $output -Algorithm SHA256).Hash
if ($hash -ne (Get-FileHash -LiteralPath $built -Algorithm SHA256).Hash) { throw 'Published installer hash mismatch' }
Copy-Item -LiteralPath (Join-Path $stage 'AcceptanceNotes.txt') -Destination (Join-Path $packageRoot ($outputName + '.验收说明.txt')) -Force
$verificationLines = @(
    "package=$output",
    "sha256=$hash",
    "bytes=$((Get-Item -LiteralPath $output).Length)",
    "source=$sourceDescription",
    "previousSha256=$previousHash",
    "verification-mode=$VerificationMode",
    "notification-identity=$notificationIdentityMode",
    "executed-acceptance-probes=$executedProbes",
    "reused-acceptance-probes=$reusedProbes",
    "skipped-acceptance-probes=$skippedProbes",
    $(if ($SkipAcceptanceProbes.Count -gt 0) { 'explicitly-skipped-probes=' + ($SkipAcceptanceProbes -join ',') }),
    'probe-evidence=probe-results.json; reused records are previous identical-input successes, not fresh runs',
    'integrity=pass',
    'all-payload-hashes=pass',
    'clean-path-webview-page-ready-and-close=pass',
    'first-visible-homepage=pass; startup-ready-gate-and-first-composed-frame',
    'install-upgrade-uninstall-and-commercial-release-eligibility=pending',
    'defaultDir=D:\sillune; existing install path reused',
    $(if ($IncludeWallpaperValidationRuntime) {
        'wallpaper-runtime=validation-only; formal-release-provenance-pending'
        'clean-path-wallpaper-runtime-version-probe=pass'
    } else {
        'wallpaper-runtime=on-demand; descriptor=wallpaper-runtime.json; archive published separately'
        'clean-path-wallpaper-runtime-version-probe=not-run-on-demand'
    })
    'clean-path-settings-account-isolated-and-lifecycle=pass'
    'clean-path-music-model-local-lyrics-session-host=pass'
    'clean-path-music-library-metadata-worker-protocol-and-persistence=pass'
    'clean-path-music-online-provider-lyrics-session-credential-lease=pass; fake-transports'
    'clean-path-music-desktop-controls-and-session=pass; offscreen-or-verification; no-widget-show-or-smtc-registration'
    'clean-path-desktop-music-library-manager-close-reopen=pass; real-webview-fake-audio-verification'
    'music-online-provenance-and-license-payload-hashes=pass; licenses/music-online'
    ("music-runtime=folia-four-platforms; files=" + $musicRuntimeVerification.files + "; packages=" + $musicRuntimeVerification.packages + "; source-files=" + $musicRuntimeVerification.sourceFiles)
    ("music-runtime-inventory-sha256=" + $musicRuntimeVerification.inventorySha256)
    ("music-runtime-delivery=" + $musicRuntimeMode + "; archive-bytes=" + $musicRuntimeDownload.size)
    ("music-runtime-download-sha256=" + $musicRuntimeDownload.sha256)
    'music-runtime-archive-payload-and-current-source-inventory=pass; every 7z entry hash verified'
    'music-runtime-descriptor-payload-hash=pass; included in complete installer extraction verification'
    if ($BundledMusicRuntime) { 'music-runtime-download-availability=not-required-bundled' }
    else { 'music-runtime-download-availability=pending-separate-upload-verification' }
    'music-background-legacy-conversion=not-run; historical-fixture-not-supplied'
    'music-real-provider-authorization-network-mutations-and-playback=pending-user-verification'
    'music-provider-lyrics=folia-protocols; real-account-coverage-and-t11-offset-ui=pending'
    'music-visual-video-settings-parity-and-process-memory-ab=pending'
    'clean-path-installer-shutdown-and-helper-hash=pass'
    'clean-path-update-observer-policy-schedule-hidden-shell=pass'
    'clean-path-update-presenter-fallback-and-real-material=pass'
    'real-account-authorization-and-profile-upload=pending-user-verification'
)
if ($notificationIdentityPackageHash) { $verificationLines += "notification-identity-package-sha256=$notificationIdentityPackageHash" }
if ($codeSigningEnabled) {
    $verificationLines += @('code-signing=owned-products-identity-installer-and-uninstaller-verified',
        "code-signing-certificate-thumbprint=$($codeSigningContext.Thumbprint)",
        "code-signing-publisher=$($codeSigningContext.Subject)", 'code-signing-evidence=signing-evidence.json')
}
if ($WallpaperValidationOnly) {
    $verificationLines += 'interactive-acceptance-probes=skipped; wallpaper-validation-only-mode'
    $verificationLines += 'desktop-state-dependent-component-probes=not-run'
} else {
    $verificationLines += @(
        'clean-path-shared-material-capture-and-lifecycle=pass',
        'visual-corner-screen-sampling=pass; strict-black-white-composition-and-independent-pixel-area-reference',
        'clean-path-local-reminders-and-shell-lifecycle=pass',
        'clean-path-todo-material-render-and-month-picker-hit-test=pass',
        'clean-path-weather-almanac-performance-organizer-lifecycle=pass',
        'clean-path-widget-slow-system-drag-release=pass',
        'clean-path-organizer-transparent-editor-composition-and-input=pass',
        'clean-path-desktop-icons-private-fixture-lifecycle=pass',
        'clean-path-taskbar-controller-and-pinned-payload=pass',
        'clean-path-animation-host-hooks-and-manager-settings=pass',
        'clean-path-animation-x86-and-x64-cross-process-fixtures=pass'
    )
}
$verificationLines += 'scope=music-settings-account-wallpaper-validation-package; calendar-and-todo-local-only; live-system-matrix-see-acceptance-notes'
$verificationLines | Set-Content -LiteralPath (Join-Path $packageRoot ($outputName + '.sha256.txt')) -Encoding utf8
Complete-PackagePhase 'delivery'
[ordered]@{totalSeconds=[math]::Round($totalWatch.Elapsed.TotalSeconds, 3); phases=@($phaseTimings.ToArray());
    executedProbes=$executedProbes; reusedProbes=$reusedProbes; skippedProbes=$skippedProbes} |
    ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $packageRoot 'timings.json') -Encoding utf8
Write-Output "PACKAGE=$output"
Write-Output "SHA256=$hash"
Write-Output "EVIDENCE=$packageRoot"
Write-Output "VERIFICATION=$VerificationMode; executed=$executedProbes; reused=$reusedProbes; skipped=$skippedProbes; seconds=$([math]::Round($totalWatch.Elapsed.TotalSeconds, 1))"
