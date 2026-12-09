<#
.SYNOPSIS
    把误写进 NTFS 备用数据流（ADS）的静态壁纸数据抢救成正常文件。

.DESCRIPTION
    旧版 mirror-wallpapers.ps1 对 URL 里的 %3A 解码后得到带冒号的路径，
    Windows 把 `demon-slayer:-kimetsu-...jpg.part` 解释成
    `demon-slayer` 文件的备用数据流 `-kimetsu-...jpg.part`，于是 175 张
    鬼灭之刃图片全部落进同一个 0 字节文件的 ADS 里。

    本脚本只读 ADS、另存为正常文件，不删除、不修改原 ADS：
      - 流长度 == 清单 sizeBytes 且 SHA-256 一致 -> 写成正式文件名；
      - 长度不足 -> 写成 `<安全文件名>.part`，交给镜像脚本断点续传；
      - 其它情况只记录，不动。

.PARAMETER Root
    镜像根目录，默认脚本所在目录下的 wallpaper-mirror。
#>
[CmdletBinding()]
param(
    [string]$Root = ''
)

$ErrorActionPreference = 'Stop'
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Root) { $Root = Join-Path $ScriptDir 'wallpaper-mirror' }

$manifestPath = Join-Path $Root 'lume\wallpapers\static\manifest.json'
$imagesDir = Join-Path $Root 'lume\wallpapers\static\images'
$basePath = Join-Path $imagesDir 'demon-slayer'

if (-not (Test-Path -LiteralPath $basePath -PathType Leaf)) {
    Write-Host '没有找到 ADS 载体文件 demon-slayer，无需抢救。' -ForegroundColor Yellow
    return
}

$manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
$records = @{}
foreach ($record in $manifest.wallpapers) {
    $fileName = [string]$record.fileName
    if ($fileName -and -not $records.ContainsKey($fileName)) {
        $records[$fileName] = $record
    }
}

$summary = [ordered]@{
    Streams       = 0
    Completed     = 0
    Resumable     = 0
    SizeMismatch  = 0
    ShaMismatch   = 0
    Unmatched     = 0
}

$streams = Get-Item -LiteralPath $basePath -Stream * |
    Where-Object { $_.Stream -ne ':$DATA' -and $_.Stream -like '*.part' }

foreach ($stream in $streams) {
    $summary.Streams++
    $streamName = [string]$stream.Stream
    $originalName = 'demon-slayer' + ':' + $streamName.Substring(0, $streamName.Length - '.part'.Length)
    $safeName = ('demon-slayer' + '_' + $streamName.Substring(0, $streamName.Length - '.part'.Length))
    $safePath = Join-Path $imagesDir $safeName

    if (-not $records.ContainsKey($originalName)) {
        $summary.Unmatched++
        Write-Host ("UNMATCHED {0}" -f $originalName) -ForegroundColor Yellow
        continue
    }

    $record = $records[$originalName]
    $expectedSize = [int64]$record.sizeBytes
    $expectedSha = ([string]$record.sha256).ToLowerInvariant()
    $streamLength = [int64]$stream.Length

    if ($streamLength -gt $expectedSize) {
        $summary.SizeMismatch++
        Write-Host ("LARGER     {0} ({1} > {2})" -f $safeName, $streamLength, $expectedSize) -ForegroundColor Yellow
        continue
    }

    # 只读一次流内容，避免逐个流反复打开。
    $bytes = Get-Content -LiteralPath $basePath -Stream $streamName -Encoding Byte -Raw

    if ($streamLength -eq $expectedSize) {
        $tempPath = $safePath + '.recovered'
        [System.IO.File]::WriteAllBytes($tempPath, $bytes)
        $actualSha = (Get-FileHash -LiteralPath $tempPath -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actualSha -eq $expectedSha) {
            Move-Item -LiteralPath $tempPath -Destination $safePath -Force
            $summary.Completed++
            Write-Host ("OK         {0}" -f $safeName) -ForegroundColor Green
        }
        else {
            Move-Item -LiteralPath $tempPath -Destination ($safePath + '.part') -Force
            $summary.ShaMismatch++
            Write-Host ("SHA-MISS   {0}" -f $safeName) -ForegroundColor Yellow
        }
        continue
    }

    # 未下完：保留为 .part，镜像脚本会用 -C - 继续续传。
    [System.IO.File]::WriteAllBytes($safePath + '.part', $bytes)
    $summary.Resumable++
    Write-Host ("PARTIAL    {0} ({1}/{2})" -f $safeName, $streamLength, $expectedSize) -ForegroundColor DarkGray
}

Write-Host ''
foreach ($key in $summary.Keys) {
    Write-Host ("{0,-12} {1}" -f $key, $summary[$key])
}
