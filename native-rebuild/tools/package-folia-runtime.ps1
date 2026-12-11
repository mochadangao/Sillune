param(
    [Parameter(Mandatory = $true)][string]$RuntimeRoot,
    [string]$OutputDirectory = 'H:\refactor\project',
    [string]$NodePath = 'C:\Program Files\nodejs\node.exe',
    [string]$SevenZipPath = '',
    [string]$PackageBaseUrl = 'https://static.lumedesktop.com/downloads'
)
$ErrorActionPreference = 'Stop'
# Public packages point at the CDN. A self-hosted repository passes the
# directory that serves the archive, e.g.
# http://10.0.0.5:9099/sillune/static/package, and the descriptor names it.
$packageBase = $PackageBaseUrl.Trim().TrimEnd('/')
if ($packageBase -notmatch '^https?://[^/?#\s]+(?:/[^?#\s]*)?$') {
    throw 'PackageBaseUrl must be an absolute http(s) directory URL without a query or fragment.'
}
$runtimeSource = Join-Path (Split-Path -Parent $PSScriptRoot) 'music-runtime'
$runtimeStage = (Resolve-Path -LiteralPath $RuntimeRoot).Path
$outputRoot = [IO.Path]::GetFullPath($OutputDirectory)
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$verifier = Join-Path $PSScriptRoot 'verify-folia-runtime.cjs'

# The download archive is a real 7z container. Use the pinned 7zr build when the
# caller does not provide one, so repeated packaging produces the same bytes.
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

# Node warnings go to stderr; keep them out of the JSON captured on stdout.
$verificationText = & $NodePath $verifier $runtimeSource $runtimeStage
if ($LASTEXITCODE -ne 0) { throw ("Music runtime source/payload verification failed: " + ($verificationText -join "`n")) }
$verification = ($verificationText -join "`n") | ConvertFrom-Json
$inventoryPath = Join-Path $runtimeStage 'runtime-inventory.json'
$inventory = Get-Content -LiteralPath $inventoryPath -Raw | ConvertFrom-Json
$inventoryHash = (Get-FileHash -LiteralPath $inventoryPath -Algorithm SHA256).Hash.ToLowerInvariant()
$expected = @{}
foreach ($file in $inventory.files) {
    $expected[[string]$file.path] = @{ bytes = [long]$file.bytes; sha256 = [string]$file.sha256 }
}
$expected['runtime-inventory.json'] = @{ bytes = (Get-Item -LiteralPath $inventoryPath).Length; sha256 = $inventoryHash }
$unpackedBytes = [long]0
foreach ($file in $expected.Values) { $unpackedBytes += [long]$file['bytes'] }
New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null

# Fixed timestamps, an explicit sorted file list and a pinned 7zr version keep
# the archive hash stable, so an unchanged runtime keeps its immutable URL.
function New-RuntimeArchive {
    param([string]$Destination, [string[]]$RelativePaths)
    $list = Join-Path $outputRoot ('SilluneMusicRuntime.pending.' + [guid]::NewGuid().ToString('N') + '.txt')
    try {
        [IO.File]::WriteAllText($list, (($RelativePaths -join "`r`n") + "`r`n"), [Text.UTF8Encoding]::new($false))
        Push-Location $runtimeStage
        try {
            $archiveOutput = & $sevenZip a -t7z -m0=lzma2 -mx=9 -ms=64m -mtm=off -mtc=off -mta=off -scsUTF-8 $Destination "@$list" 2>&1
            if ($LASTEXITCODE -ne 0) { throw ("7z archive creation failed ($LASTEXITCODE): " + ($archiveOutput -join "`n")) }
        } finally { Pop-Location }
    } finally {
        if (Test-Path -LiteralPath $list) { Remove-Item -LiteralPath $list -Force }
    }
}

function Test-RuntimeArchive {
    param([string]$Archive, [hashtable]$Expected)
    $root = Join-Path $outputRoot ('SilluneMusicRuntime.verify.' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Force -Path $root | Out-Null
    try {
        $extractOutput = & $sevenZip x -y "-o$root" $Archive 2>&1
        if ($LASTEXITCODE -ne 0) { throw ("7z archive extraction failed ($LASTEXITCODE): " + ($extractOutput -join "`n")) }
        $actual = @{}
        foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File) {
            $relative = $file.FullName.Substring($root.Length).TrimStart([char[]]@('\', '/')).Replace('\', '/')
            if ($actual.ContainsKey($relative)) { throw "Duplicate runtime archive path: $relative" }
            $actual[$relative] = $file
        }
        if ($actual.Count -ne $Expected.Count) { throw 'Unexpected runtime archive entry count.' }
        foreach ($relative in $Expected.Keys) {
            if (-not $actual.ContainsKey($relative)) { throw "Missing runtime archive entry: $relative" }
            if ($actual[$relative].Length -ne [long]$Expected[$relative]['bytes']) { throw "Runtime archive length mismatch: $relative" }
            $hash = (Get-FileHash -LiteralPath $actual[$relative].FullName -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($hash -cne [string]$Expected[$relative]['sha256']) { throw "Runtime archive hash mismatch: $relative" }
        }
    } finally {
        Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
    }
}

$temporary = Join-Path $outputRoot ('SilluneMusicRuntime.pending.' + [guid]::NewGuid().ToString('N') + '.7z')
try {
    $reusedArchive = $null
    $previousDescriptorPath = Join-Path $outputRoot 'music-runtime.json'
    if (Test-Path -LiteralPath $previousDescriptorPath) {
        $previous = Get-Content -LiteralPath $previousDescriptorPath -Raw | ConvertFrom-Json
        if ($previous.schemaVersion -eq 1 -and $previous.id -ceq $inventoryHash -and $previous.sha256 -cmatch '^[0-9a-f]{64}$') {
            $candidate = Join-Path $outputRoot ('SilluneMusicRuntime-' + $previous.sha256.Substring(0, 16) + '.7z')
            if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                if ((Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash -ine $previous.sha256 -or
                    (Get-Item -LiteralPath $candidate).Length -ne $previous.size) { throw 'Prepared runtime archive differs from its descriptor.' }
                $reusedArchive = $candidate
            }
        }
    }
    if ($reusedArchive) {
        # Preserve the prepared URL even when the installer is subsequently
        # built under a different 7zr version.
        [IO.File]::Copy($reusedArchive, $temporary, $false)
    } else {
        $relativePaths = [string[]]$expected.Keys
        [Array]::Sort($relativePaths, [StringComparer]::Ordinal)
        New-RuntimeArchive $temporary $relativePaths
    }

    # Extract the finished archive and hash every file, so the descriptor only
    # points at bytes the app can actually verify after download.
    Test-RuntimeArchive $temporary $expected
    $finalVerification = & $NodePath $verifier $runtimeSource $runtimeStage
    if ($LASTEXITCODE -ne 0) { throw 'Runtime source changed while creating the download archive.' }
    if ((($finalVerification -join "`n") | ConvertFrom-Json).inventorySha256 -cne $inventoryHash) {
        throw 'Runtime inventory changed while creating the download archive.'
    }
    $archiveHash = (Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash.ToLowerInvariant()
    $archiveBytes = (Get-Item -LiteralPath $temporary).Length
    $archiveName = 'SilluneMusicRuntime-' + $archiveHash.Substring(0, 16) + '.7z'
    $archivePath = Join-Path $outputRoot $archiveName
    if (Test-Path -LiteralPath $archivePath) {
        if ((Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash -ine $archiveHash) { throw 'Existing immutable runtime archive has a different hash.' }
        Remove-Item -LiteralPath $temporary
    } else {
        Move-Item -LiteralPath $temporary -Destination $archivePath
    }
    $objectKey = ([uri]$packageBase).AbsolutePath.Trim('/') + '/' + $archiveName
    $descriptor = [ordered]@{
        schemaVersion = 1
        id = $inventoryHash
        url = $packageBase + '/' + $archiveName
        sha256 = $archiveHash
        size = $archiveBytes
        unpackedBytes = $unpackedBytes
    }
    $descriptorPath = Join-Path $outputRoot 'music-runtime.json'
    $uploadManifestPath = Join-Path $outputRoot 'SilluneMusicRuntime-upload.json'
    $encoding = [Text.UTF8Encoding]::new($false)
    [IO.File]::WriteAllText($descriptorPath, ($descriptor | ConvertTo-Json) + "`n", $encoding)
    $uploadManifest = [ordered]@{
        schemaVersion = 1
        status = 'prepared-not-uploaded'
        descriptorPath = $descriptorPath
        runtimeId = $inventoryHash
        sourceFilesVerified = $verification.sourceFiles
        archiveEntriesVerified = $expected.Count
        files = @([ordered]@{ localPath = $archivePath; objectKey = $objectKey;
            url = $descriptor.url; sha256 = $archiveHash; size = $archiveBytes })
    }
    [IO.File]::WriteAllText($uploadManifestPath, ($uploadManifest | ConvertTo-Json -Depth 5) + "`n", $encoding)
    [pscustomobject]@{ archivePath = $archivePath; descriptorPath = $descriptorPath; uploadManifestPath = $uploadManifestPath;
        id = $inventoryHash; sha256 = $archiveHash; size = $archiveBytes; unpackedBytes = $unpackedBytes;
        archiveEntries = $expected.Count; sourceFiles = $verification.sourceFiles }
} finally {
    if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
}
