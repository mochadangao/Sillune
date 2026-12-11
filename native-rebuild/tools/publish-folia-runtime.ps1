param(
    [string]$PackageDirectory = '',
    [Parameter(Mandatory = $true)][string]$Destination,
    [switch]$SkipUrlCheck
)
$ErrorActionPreference = 'Stop'
# Publishes every prepared on-demand runtime archive named by a descriptor in
# PackageDirectory (music-runtime.json, wallpaper-runtime.json). The destination
# is a local or UNC directory, for example \\172.168.11.187\sillune\static\package
# (the sillune share root is the wallpaper repository root E:\sillune). Windows
# credentials must already exist for a UNC destination (Credential Manager); no
# secret is stored here.

if (-not $PackageDirectory) {
    $PackageDirectory = Join-Path $PSScriptRoot '..\..\build-artifacts\native-rebuild\package-output'
}
$packageRoot = [IO.Path]::GetFullPath($PackageDirectory)
$targetRoot = $Destination.TrimEnd('\', '/')
if (-not (Test-Path -LiteralPath $targetRoot -PathType Container)) {
    New-Item -ItemType Directory -Force -Path $targetRoot | Out-Null
}

$components = @(
    [ordered]@{ name = 'music'; descriptor = 'music-runtime.json'; prefix = 'SilluneMusicRuntime-' },
    [ordered]@{ name = 'wallpaper'; descriptor = 'wallpaper-runtime.json'; prefix = 'SilluneWallpaperRuntime-' },
    [ordered]@{ name = 'taskbar-frameworks'; descriptor = 'taskbar-frameworks.json'; prefix = 'SilluneTaskbarFrameworks-' }
)
$published = [Collections.Generic.List[object]]::new()
foreach ($component in $components) {
    $descriptorPath = Join-Path $packageRoot $component.descriptor
    if (-not (Test-Path -LiteralPath $descriptorPath -PathType Leaf)) { continue }
    $descriptor = Get-Content -LiteralPath $descriptorPath -Raw | ConvertFrom-Json
    if ($descriptor.sha256 -notmatch '^[0-9a-f]{64}$') { throw "The $($component.name) descriptor has no valid sha256." }
    $archive = Join-Path $packageRoot ($component.prefix + $descriptor.sha256.Substring(0, 16) + '.7z')
    if (-not (Test-Path -LiteralPath $archive -PathType Leaf)) { throw "Missing runtime archive: $archive" }
    $localHash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    $localBytes = (Get-Item -LiteralPath $archive).Length
    if ($localHash -cne $descriptor.sha256 -or $localBytes -ne [long]$descriptor.size) {
        throw "The $($component.name) runtime archive does not match its descriptor."
    }

    $target = Join-Path $targetRoot (Split-Path $archive -Leaf)
    $reused = $false
    if (Test-Path -LiteralPath $target -PathType Leaf) {
        $remoteHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()
        $reused = $remoteHash -ceq $localHash
    }
    if (-not $reused) {
        # /R:2 /W:2 keeps a transient share lock from failing the publish;
        # robocopy exits below 8 for success and "copied".
        & robocopy.exe (Split-Path $archive -Parent) $targetRoot (Split-Path $archive -Leaf) /R:2 /W:2 /NFL /NDL /NJH /NJS /NP | Out-Null
        if ($LASTEXITCODE -ge 8) { throw "Copying the $($component.name) runtime archive failed (robocopy $LASTEXITCODE)." }
        if (-not (Test-Path -LiteralPath $target -PathType Leaf)) { throw "The runtime archive did not arrive at $target" }
        $remoteHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($remoteHash -cne $localHash) { throw 'The published runtime archive differs from the local file.' }
    }

    $urlStatus = $null
    if (-not $SkipUrlCheck) {
        if ($descriptor.url -notmatch '^https?://') { throw "The $($component.name) runtime descriptor url is not an absolute http(s) address." }
        # The server can lag a moment behind the copy on some shares; retry briefly.
        for ($attempt = 1; $attempt -le 5; $attempt++) {
            $head = (& curl.exe -sS -o NUL -w '%{http_code}' --max-time 20 -I $descriptor.url)
            $head = ($head -join ' ').Trim()
            $urlStatus = if ($head -match '^\d{3}$') { [int]$head } else { 0 }
            if ($urlStatus -eq 200) { break }
            Start-Sleep -Seconds 2
        }
        if ($urlStatus -ne 200) { throw "Published $($component.name) archive is not served yet ($urlStatus): $($descriptor.url)" }
    }
    $published.Add([ordered]@{
        name = $component.name
        localPath = $archive
        targetPath = $target
        sha256 = $localHash
        size = $localBytes
        url = $descriptor.url
        urlStatus = $urlStatus
        reused = $reused
    })
}
if ($published.Count -eq 0) { throw "No runtime descriptor was found in $packageRoot" }
[ordered]@{ status = 'published'; components = $published } | ConvertTo-Json -Depth 5
