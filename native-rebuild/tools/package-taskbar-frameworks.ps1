param(
    [Parameter(Mandatory = $true)][ValidateSet('x64', 'arm64')][string]$Architecture,
    [string]$FrameworksRoot = '',
    [string]$OutputDirectory = 'H:\refactor\project',
    [string]$PackageBaseUrl = 'https://static.lumedesktop.com/downloads',
    [string]$SevenZipPath = ''
)
$ErrorActionPreference = 'Stop'
# Builds the on-demand WinUI framework archive (VCLibs + UI.Xaml) and the
# taskbar-frameworks.json descriptor. The installer omits the appx packages and
# the taskbar downloads this archive only when the machine has no registered
# framework of a sufficient version. The archive layout is flat, matching the
# pinned names in platform/windows/taskbar/taskbar_payload.cpp.
$packageBase = $PackageBaseUrl.Trim().TrimEnd('/')
if ($packageBase -notmatch '^https?://[^/?#\s]+(?:/[^?#\s]*)?$') {
    throw 'PackageBaseUrl must be an absolute http(s) directory URL without a query or fragment.'
}
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
if (-not $FrameworksRoot) {
    $FrameworksRoot = Join-Path $repoRoot ('native-rebuild/vendor/taskbar-runtime/2026.1/' + $Architecture + '/frameworks')
}
$sourceRoot = (Resolve-Path -LiteralPath $FrameworksRoot).Path
$outputRoot = [IO.Path]::GetFullPath($OutputDirectory)
$names = @('VCLibs.appx', 'Microsoft.UI.Xaml.2.8.appx')
$expectedHashes = if ($Architecture -eq 'arm64') {
    @{
        'VCLibs.appx' = 'C73D0F55DDA331F9DCBEFC99FF5A420B62120773D2917387639382AA478533EE'
        'Microsoft.UI.Xaml.2.8.appx' = '052AB1507191902467340A3856BE4A77C3A6AD51A7A33CAE54CC1F5C813E500A'
    }
} else {
    @{
        'VCLibs.appx' = '9C17B521F9D690A1F504DA5108ED6EEC5669EB3A8FD1331EEF43E40D84E74283'
        'Microsoft.UI.Xaml.2.8.appx' = '1421DBA0B7F1DA87E6AD52E17C25D38BCD2159BD7F91C85034CFA837238ABAAA'
    }
}
foreach ($name in $names) {
    $path = Join-Path $sourceRoot $name
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing taskbar framework input: $path" }
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expectedHashes[$name]) {
        throw "Unexpected taskbar framework hash: $name"
    }
}

function Resolve-SevenZip {
    param([string]$Explicit)
    if ($Explicit) { return (Resolve-Path -LiteralPath $Explicit).Path }
    if ($env:SILLUNE_7ZR) { return (Resolve-Path -LiteralPath $env:SILLUNE_7ZR).Path }
    $candidate = Join-Path $repoRoot 'build-artifacts\tools\7z\7zr.exe'
    $pinnedHash = '256feca8e274e5da655e2a284fabafd9f554365eb164862089dacd4e8276d282'
    if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) {
        New-Item -ItemType Directory -Force -Path (Split-Path $candidate -Parent) | Out-Null
        Invoke-WebRequest -UseBasicParsing -Uri 'https://www.7-zip.org/a/7zr.exe' -OutFile $candidate -TimeoutSec 120
    }
    if ((Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash.ToLowerInvariant() -ne $pinnedHash) {
        throw 'The pinned build-artifacts\tools\7z\7zr.exe does not match its SHA-256. Set SILLUNE_7ZR to a trusted 7zr.exe.'
    }
    return $candidate
}
$sevenZip = Resolve-SevenZip $SevenZipPath

New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null
$stage = Join-Path $outputRoot ('SilluneTaskbarFrameworks.source.' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $stage | Out-Null
try {
    foreach ($name in $names) { Copy-Item -LiteralPath (Join-Path $sourceRoot $name) -Destination (Join-Path $stage $name) }

    # The descriptor id is the SHA-256 of this exact inventory file; the client
    # rejects an archive whose inventory bytes do not match it.
    $entries = @(Get-ChildItem -LiteralPath $stage -File | Sort-Object Name | ForEach-Object {
        [ordered]@{ path = $_.Name; bytes = $_.Length;
            sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant() }
    })
    $inventory = [ordered]@{ files = $entries }
    $inventoryPath = Join-Path $stage 'runtime-inventory.json'
    $encoding = [Text.UTF8Encoding]::new($false)
    [IO.File]::WriteAllText($inventoryPath, ($inventory | ConvertTo-Json -Depth 5), $encoding)
    $inventoryHash = (Get-FileHash -LiteralPath $inventoryPath -Algorithm SHA256).Hash.ToLowerInvariant()

    $expected = @{}
    foreach ($file in $entries) { $expected[[string]$file.path] = @{ bytes = [long]$file.bytes; sha256 = [string]$file.sha256 } }
    $expected['runtime-inventory.json'] = @{ bytes = (Get-Item -LiteralPath $inventoryPath).Length; sha256 = $inventoryHash }
    $unpackedBytes = [long]0
    foreach ($file in $expected.Values) { $unpackedBytes += [long]$file['bytes'] }

    $relativePaths = [string[]]$expected.Keys
    [Array]::Sort($relativePaths, [StringComparer]::Ordinal)
    $temporary = Join-Path $outputRoot ('SilluneTaskbarFrameworks.pending.' + [guid]::NewGuid().ToString('N') + '.7z')
    $list = Join-Path $outputRoot ('SilluneTaskbarFrameworks.pending.' + [guid]::NewGuid().ToString('N') + '.txt')
    try {
        [IO.File]::WriteAllText($list, (($relativePaths -join "`r`n") + "`r`n"), $encoding)
        Push-Location $stage
        try {
            $archiveOutput = & $sevenZip a -t7z -m0=lzma2 -mx=9 -ms=64m -mtm=off -mtc=off -mta=off -scsUTF-8 $temporary "@$list" 2>&1
            if ($LASTEXITCODE -ne 0) { throw ("7z archive creation failed ($LASTEXITCODE): " + ($archiveOutput -join "`n")) }
        } finally { Pop-Location }

        $verifyRoot = Join-Path $outputRoot ('SilluneTaskbarFrameworks.verify.' + [guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Force -Path $verifyRoot | Out-Null
        try {
            $extractOutput = & $sevenZip x -y "-o$verifyRoot" $temporary 2>&1
            if ($LASTEXITCODE -ne 0) { throw ("7z archive extraction failed ($LASTEXITCODE): " + ($extractOutput -join "`n")) }
            $actual = @(Get-ChildItem -LiteralPath $verifyRoot -Recurse -File)
            if ($actual.Count -ne $expected.Count) { throw 'Unexpected taskbar framework archive entry count.' }
            foreach ($file in $actual) {
                $relative = $file.FullName.Substring($verifyRoot.Length).TrimStart([char[]]@('\', '/')).Replace('\', '/')
                if (-not $expected.ContainsKey($relative)) { throw "Unexpected taskbar framework archive entry: $relative" }
                if ($file.Length -ne [long]$expected[$relative]['bytes']) { throw "Taskbar framework length mismatch: $relative" }
                if ((Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant() -cne [string]$expected[$relative]['sha256']) {
                    throw "Taskbar framework hash mismatch: $relative"
                }
            }
        } finally {
            Remove-Item -LiteralPath $verifyRoot -Recurse -Force -ErrorAction SilentlyContinue
        }

        $archiveHash = (Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash.ToLowerInvariant()
        $archiveBytes = (Get-Item -LiteralPath $temporary).Length
        $archivePath = Join-Path $outputRoot ('SilluneTaskbarFrameworks-' + $archiveHash.Substring(0, 16) + '.7z')
        if (Test-Path -LiteralPath $archivePath) {
            if ((Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash -ine $archiveHash) {
                throw 'Existing immutable taskbar framework archive has a different hash.'
            }
            Remove-Item -LiteralPath $temporary
        } else {
            Move-Item -LiteralPath $temporary -Destination $archivePath
        }
        $descriptor = [ordered]@{
            schemaVersion = 1
            id = $inventoryHash
            url = $packageBase + '/' + (Split-Path $archivePath -Leaf)
            sha256 = $archiveHash
            size = $archiveBytes
            unpackedBytes = $unpackedBytes
        }
        $descriptorPath = Join-Path $outputRoot 'taskbar-frameworks.json'
        [IO.File]::WriteAllText($descriptorPath, ($descriptor | ConvertTo-Json) + "`n", $encoding)
        [pscustomobject]@{ archivePath = $archivePath; descriptorPath = $descriptorPath; id = $inventoryHash;
            sha256 = $archiveHash; size = $archiveBytes; unpackedBytes = $unpackedBytes; archiveEntries = $expected.Count }
    } finally {
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
        if (Test-Path -LiteralPath $list) { Remove-Item -LiteralPath $list }
    }
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}
