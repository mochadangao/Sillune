param(
    [Parameter(Mandatory = $true)][string]$RuntimeRoot,
    [Parameter(Mandatory = $true)][string]$StreamDll,
    [string]$OutputDirectory = 'H:\refactor\project',
    [string]$PackageBaseUrl = 'https://static.lumedesktop.com/downloads',
    [string]$SevenZipPath = ''
)
$ErrorActionPreference = 'Stop'
# Builds the on-demand wallpaper player archive (mpv + decoder + stream plugin)
# and the wallpaper-runtime.json descriptor the client reads from the install
# directory. The archive layout is flat: the client extracts it into its own
# verified cache folder and launches <cache>\mpv.exe.
$packageBase = $PackageBaseUrl.Trim().TrimEnd('/')
if ($packageBase -notmatch '^https?://[^/?#\s]+(?:/[^?#\s]*)?$') {
    throw 'PackageBaseUrl must be an absolute http(s) directory URL without a query or fragment.'
}
$runtimeSource = (Resolve-Path -LiteralPath $RuntimeRoot).Path
$streamSource = (Resolve-Path -LiteralPath $StreamDll).Path
$outputRoot = [IO.Path]::GetFullPath($OutputDirectory)
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent

# Pinned validation copies; a different player must be reviewed and re-pinned
# before packaging accepts it.
$expectedHashes = @{
    'mpv.exe' = '3BA74E88277E76E830967BEA421E63492A43603F6950858B1217CC57C2D1A4E5'
    'd3dcompiler_43.dll' = '4B074A3976399DC735484F5D43D04B519B7BDEE8AC719D9AB8ED6BD4E6BE0345'
}
foreach ($name in $expectedHashes.Keys) {
    $path = Join-Path $runtimeSource $name
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Missing wallpaper runtime input: $path" }
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $expectedHashes[$name]) {
        throw "Unexpected wallpaper runtime hash: $name"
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
$stage = Join-Path $outputRoot ('SilluneWallpaperRuntime.source.' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $stage | Out-Null
try {
    foreach ($name in $expectedHashes.Keys) { Copy-Item -LiteralPath (Join-Path $runtimeSource $name) -Destination (Join-Path $stage $name) }
    Copy-Item -LiteralPath $streamSource -Destination (Join-Path $stage 'sillune-mpv-stream.dll')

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

    function New-RuntimeArchive {
        param([string]$Destination)
        $relativePaths = [string[]]$expected.Keys
        [Array]::Sort($relativePaths, [StringComparer]::Ordinal)
        $list = Join-Path $outputRoot ('SilluneWallpaperRuntime.pending.' + [guid]::NewGuid().ToString('N') + '.txt')
        try {
            [IO.File]::WriteAllText($list, (($relativePaths -join "`r`n") + "`r`n"), $encoding)
            Push-Location $stage
            try {
                $archiveOutput = & $sevenZip a -t7z -m0=lzma2 -mx=9 -ms=64m -mtm=off -mtc=off -mta=off -scsUTF-8 $Destination "@$list" 2>&1
                if ($LASTEXITCODE -ne 0) { throw ("7z archive creation failed ($LASTEXITCODE): " + ($archiveOutput -join "`n")) }
            } finally { Pop-Location }
        } finally {
            if (Test-Path -LiteralPath $list) { Remove-Item -LiteralPath $list -Force }
        }
    }

    function Test-RuntimeArchive {
        param([string]$Archive)
        $root = Join-Path $outputRoot ('SilluneWallpaperRuntime.verify.' + [guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Force -Path $root | Out-Null
        try {
            $extractOutput = & $sevenZip x -y "-o$root" $Archive 2>&1
            if ($LASTEXITCODE -ne 0) { throw ("7z archive extraction failed ($LASTEXITCODE): " + ($extractOutput -join "`n")) }
            $actual = @(Get-ChildItem -LiteralPath $root -Recurse -File)
            if ($actual.Count -ne $expected.Count) { throw 'Unexpected wallpaper runtime archive entry count.' }
            foreach ($file in $actual) {
                $relative = $file.FullName.Substring($root.Length).TrimStart([char[]]@('\', '/')).Replace('\', '/')
                if (-not $expected.ContainsKey($relative)) { throw "Unexpected wallpaper runtime archive entry: $relative" }
                if ($file.Length -ne [long]$expected[$relative]['bytes']) { throw "Wallpaper runtime length mismatch: $relative" }
                if ((Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant() -cne [string]$expected[$relative]['sha256']) {
                    throw "Wallpaper runtime hash mismatch: $relative"
                }
            }
        } finally {
            Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
        }
    }

    $temporary = Join-Path $outputRoot ('SilluneWallpaperRuntime.pending.' + [guid]::NewGuid().ToString('N') + '.7z')
    try {
        $reusedArchive = $null
        $previousDescriptorPath = Join-Path $outputRoot 'wallpaper-runtime.json'
        if (Test-Path -LiteralPath $previousDescriptorPath) {
            $previous = Get-Content -LiteralPath $previousDescriptorPath -Raw | ConvertFrom-Json
            if ($previous.schemaVersion -eq 1 -and $previous.id -ceq $inventoryHash -and $previous.sha256 -cmatch '^[0-9a-f]{64}$') {
                $candidate = Join-Path $outputRoot ('SilluneWallpaperRuntime-' + $previous.sha256.Substring(0, 16) + '.7z')
                if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                    if ((Get-FileHash -LiteralPath $candidate -Algorithm SHA256).Hash -ine $previous.sha256 -or
                        (Get-Item -LiteralPath $candidate).Length -ne $previous.size) { throw 'Prepared wallpaper runtime archive differs from its descriptor.' }
                    $reusedArchive = $candidate
                }
            }
        }
        if ($reusedArchive) { [IO.File]::Copy($reusedArchive, $temporary, $false) }
        else { New-RuntimeArchive $temporary }

        Test-RuntimeArchive $temporary
        $archiveHash = (Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash.ToLowerInvariant()
        $archiveBytes = (Get-Item -LiteralPath $temporary).Length
        $archiveName = 'SilluneWallpaperRuntime-' + $archiveHash.Substring(0, 16) + '.7z'
        $archivePath = Join-Path $outputRoot $archiveName
        if (Test-Path -LiteralPath $archivePath) {
            if ((Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash -ine $archiveHash) { throw 'Existing immutable wallpaper runtime archive has a different hash.' }
            Remove-Item -LiteralPath $temporary
        } else {
            Move-Item -LiteralPath $temporary -Destination $archivePath
        }
        $descriptor = [ordered]@{
            schemaVersion = 1
            id = $inventoryHash
            url = $packageBase + '/' + $archiveName
            sha256 = $archiveHash
            size = $archiveBytes
            unpackedBytes = $unpackedBytes
        }
        $descriptorPath = Join-Path $outputRoot 'wallpaper-runtime.json'
        [IO.File]::WriteAllText($descriptorPath, ($descriptor | ConvertTo-Json) + "`n", $encoding)
        [pscustomobject]@{ archivePath = $archivePath; descriptorPath = $descriptorPath; id = $inventoryHash;
            sha256 = $archiveHash; size = $archiveBytes; unpackedBytes = $unpackedBytes; archiveEntries = $expected.Count }
    } finally {
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary }
    }
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}
