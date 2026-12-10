<#
.SYNOPSIS
    批量下载 Sillune / Lume 官方壁纸清单（static.lumedesktop.com）里的全部壁纸。

.DESCRIPTION
    读取公开的壁纸清单 JSON，按清单中每一项的 downloadUrl 下载到本地：
      * official 集合：动态壁纸（视频，603 项，约 37.7 GB）
      * static   集合：静态壁纸（图片，7438 项，约 37.0 GB）
    支持断点续传（已存在且字节数一致的文件直接跳过）、SHA-256 校验、失败重试、
    多线程分片下载，以及把下载结果写成 index.json 方便后续检索。

.PARAMETER Collection
    all（默认）/ official（只下视频）/ static（只下图片）。

.PARAMETER OutDir
    下载根目录，默认是本脚本所在目录下的 wallpapers。

.PARAMETER Parallel
    并发下载的线程数，默认 4。不要调太高，给 CDN 留点余量。

.PARAMETER Limit
    只下载前 N 项，用于先跑一小批验证，默认 0 表示不限。

.PARAMETER Retry
    单个文件失败后的重试次数，默认 3。

.PARAMETER SkipVerify
    跳过 SHA-256 校验（更快，但无法发现内容损坏）。

.PARAMETER DryRun
    只列出将要下载的条目和总大小，不实际下载。

.EXAMPLE
    .\download-wallpapers.ps1 -Collection official -Limit 5

.EXAMPLE
    .\download-wallpapers.ps1 -Collection all -Parallel 6
#>
[CmdletBinding()]
param(
    [ValidateSet('all', 'official', 'static')]
    [string]$Collection = 'all',

    [string]$OutDir = (Join-Path $PSScriptRoot 'wallpapers'),

    [ValidateRange(1, 16)]
    [int]$Parallel = 4,

    [ValidateRange(0, 100000)]
    [int]$Limit = 0,

    [ValidateRange(1, 10)]
    [int]$Retry = 3,

    [switch]$SkipVerify,

    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$Manifests = @{
    official = 'https://static.lumedesktop.com/lume/wallpapers/official/manifest.json'
    static   = 'https://static.lumedesktop.com/lume/wallpapers/static/manifest.json'
}

function Get-Manifest {
    param([string]$Name, [string]$Url, [string]$CacheDir)

    $cache = Join-Path $CacheDir "manifest-$Name.json"
    if (Test-Path -LiteralPath $cache) {
        $age = (Get-Date) - (Get-Item -LiteralPath $cache).LastWriteTime
        if ($age.TotalHours -lt 24) {
            Write-Host ("  {0}: 使用本地缓存清单（{1:N1} 小时前）" -f $Name, $age.TotalHours) -ForegroundColor DarkGray
            return Get-Content -LiteralPath $cache -Raw -Encoding UTF8 | ConvertFrom-Json
        }
    }

    Write-Host "  ${Name}: 拉取清单 $Url" -ForegroundColor DarkGray
    $resp = Invoke-WebRequest -Uri $Url -UseBasicParsing -TimeoutSec 300
    $text = [System.Text.Encoding]::UTF8.GetString($resp.RawContentStream.ToArray())
    New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null
    [System.IO.File]::WriteAllText($cache, $text, [System.Text.UTF8Encoding]::new($false))
    return $text | ConvertFrom-Json
}

function ConvertTo-CatalogItem {
    param($Record, [string]$CollectionName)

    $url = [string]$Record.downloadUrl
    if (-not $url) { $url = [string]$Record.mediaUrl }
    if (-not $url) { return $null }
    # 清单里混着 http 的旧地址，统一升级到 https
    if ($url -like 'http://*') { $url = 'https://' + $url.Substring(7) }

    $type = if ($Record.type -eq 'video') { 'video' } else { 'image' }

    # 相对路径：static 集合自带 relativePath，official 用类型目录 + id + 扩展名
    $rel = [string]$Record.relativePath
    if (-not $rel) {
        $ext = '.bin'
        if ($type -eq 'video') {
            $ext = '.mp4'
        }
        else {
            try {
                $leaf = [System.IO.Path]::GetFileName(([Uri]$url).AbsolutePath)
                $e = [System.IO.Path]::GetExtension($leaf)
                if ($e) { $ext = $e.ToLowerInvariant() }
            }
            catch { $ext = '.jpg' }
        }
        $rel = if ($type -eq 'video') { "videos/$($Record.id)$ext" } else { "images/$($Record.id)$ext" }
    }
    $rel = $rel -replace '/', '\'

    $localPath = Join-Path (Join-Path $OutDir $CollectionName) $rel
    # 兜底：id 里可能出现非法字符
    $invalid = [System.IO.Path]::GetInvalidFileNameChars()
    $leafName = [System.IO.Path]::GetFileName($localPath)
    $cleanLeaf = -join ($leafName.ToCharArray() | ForEach-Object { if ($invalid -contains $_) { '_' } else { $_ } })
    $localPath = Join-Path ([System.IO.Path]::GetDirectoryName($localPath)) $cleanLeaf

    $size = 0L
    if ($Record.sizeBytes -and [int64]::TryParse([string]$Record.sizeBytes, [ref]$size)) { }
    else { $size = 0L }

    [pscustomobject]@{
        Id         = [string]$Record.id
        Title      = if ($Record.title) { [string]$Record.title } elseif ($Record.name) { [string]$Record.name } else { [string]$Record.id }
        Collection = $CollectionName
        Type       = $type
        Url        = $url
        SizeBytes  = $size
        Sha256     = if ($Record.sha256) { ([string]$Record.sha256).ToUpperInvariant() } else { '' }
        LocalPath  = $localPath
    }
}

# ---------------------------------------------------------------- 收集清单
Write-Host '== 收集壁纸清单 ==' -ForegroundColor Cyan
$cacheDir = Join-Path $OutDir '_manifests'
$names = if ($Collection -eq 'all') { @('official', 'static') } else { @($Collection) }

$items = New-Object System.Collections.Generic.List[object]
foreach ($name in $names) {
    $manifest = Get-Manifest -Name $name -Url $Manifests[$name] -CacheDir $cacheDir
    $n = 0
    foreach ($record in $manifest.wallpapers) {
        $item = ConvertTo-CatalogItem -Record $record -CollectionName $name
        if ($null -ne $item) { $items.Add($item); $n++ }
    }
    Write-Host ("  {0}: {1} 项" -f $name, $n) -ForegroundColor DarkGray
}

if ($Limit -gt 0 -and $items.Count -gt $Limit) {
    $items = $items.GetRange(0, $Limit)
}

$totalBytes = ($items | Measure-Object -Property SizeBytes -Sum).Sum
$pending = @($items | Where-Object {
        if (-not (Test-Path -LiteralPath $_.LocalPath)) { return $true }
        $len = (Get-Item -LiteralPath $_.LocalPath).Length
        return -not ($_.SizeBytes -gt 0 -and $len -eq $_.SizeBytes)
    })
$pendingBytes = ($pending | Measure-Object -Property SizeBytes -Sum).Sum

Write-Host ''
Write-Host ('== 计划下载 {0} / {1} 项，约 {2:N1} GB（总 {3:N1} GB）==' -f $pending.Count, $items.Count,
    ($pendingBytes / 1GB), ($totalBytes / 1GB)) -ForegroundColor Cyan
Write-Host ("   保存到: {0}" -f $OutDir) -ForegroundColor DarkGray

if ($DryRun) {
    $items | ForEach-Object { '{0,-10} {1,10:N1} MB  {2}' -f $_.Type, ($_.SizeBytes / 1MB), $_.LocalPath }
    return
}

if ($pending.Count -eq 0) {
    Write-Host '所有文件都已下载完成。' -ForegroundColor Green
    return
}

# ---------------------------------------------------------------- 分片下载
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$started = Get-Date
$sync = [hashtable]::Synchronized(@{
        Lock   = New-Object object
        Done   = 0
        Failed = 0
        Bytes  = 0L
        Errors = (New-Object System.Collections.ArrayList)
    })

$chunkCount = [Math]::Min($Parallel, $pending.Count)
$chunks = New-Object System.Collections.ArrayList
for ($i = 0; $i -lt $chunkCount; $i++) { [void]$chunks.Add((New-Object System.Collections.ArrayList)) }
$cursor = 0
foreach ($p in $pending) {
    [void]$chunks[$cursor % $chunkCount].Add($p)
    $cursor++
}

$worker = {
    param($batch, $retry, $verify, $sync)

    foreach ($it in $batch) {
        try {
            $dir = [System.IO.Path]::GetDirectoryName($it.LocalPath)
            if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }

            $needDownload = $true
            if (Test-Path -LiteralPath $it.LocalPath) {
                $len = (Get-Item -LiteralPath $it.LocalPath).Length
                if ($it.SizeBytes -gt 0 -and $len -eq $it.SizeBytes) { $needDownload = $false }
            }

            if ($needDownload) {
                $part = $it.LocalPath + '.part'
                if (Test-Path -LiteralPath $part) { Remove-Item -LiteralPath $part -Force }
                $ok = $false
                $lastError = $null
                for ($attempt = 1; $attempt -le $retry; $attempt++) {
                    try {
                        Invoke-WebRequest -Uri $it.Url -OutFile $part -UseBasicParsing -TimeoutSec 1800
                        $ok = $true
                        break
                    }
                    catch {
                        $lastError = $_.Exception.Message
                        if ($attempt -lt $retry) { Start-Sleep -Seconds ([Math]::Min(30, 3 * $attempt)) }
                    }
                }
                if (-not $ok) { throw "下载失败（重试 $retry 次）：$lastError" }

                if ($it.SizeBytes -gt 0 -and (Get-Item -LiteralPath $part).Length -ne $it.SizeBytes) {
                    $got = (Get-Item -LiteralPath $part).Length
                    throw "大小不符：期望 $($it.SizeBytes)，实际 $got"
                }

                Move-Item -LiteralPath $part -Destination $it.LocalPath -Force

                if ($verify -and $it.Sha256) {
                    $hash = (Get-FileHash -LiteralPath $it.LocalPath -Algorithm SHA256).Hash
                    if ($hash -ne $it.Sha256) { throw "SHA-256 不匹配：期望 $($it.Sha256)，实际 $hash" }
                }
            }

            $sync.Done = $sync.Done + 1
            $sync.Bytes = $sync.Bytes + [int64]$it.SizeBytes
        }
        catch {
            $sync.Failed = $sync.Failed + 1
            [System.Threading.Monitor]::Enter($sync.Lock)
            try { [void]$sync.Errors.Add(("{0} | {1}" -f $it.Id, $_.Exception.Message)) }
            finally { [System.Threading.Monitor]::Exit($sync.Lock) }
        }
    }
}

$pool = [runspacefactory]::CreateRunspacePool(1, $chunkCount)
$pool.Open()
$runs = @()
foreach ($batch in $chunks) {
    if ($batch.Count -eq 0) { continue }
    $ps = [powershell]::Create()
    $ps.RunspacePool = $pool
    [void]$ps.AddScript($worker).
        AddParameter('batch', $batch).
        AddParameter('retry', $Retry).
        AddParameter('verify', (-not $SkipVerify)).
        AddParameter('sync', $sync)
    $runs += [pscustomobject]@{ PS = $ps; Handle = $ps.BeginInvoke() }
}

Write-Host ''
$lastReport = Get-Date
while (@($runs | Where-Object { -not $_.Handle.IsCompleted }).Count -gt 0) {
    Start-Sleep -Seconds 5
    if (((Get-Date) - $lastReport).TotalSeconds -ge 15) {
        $lastReport = Get-Date
        $elapsed = (Get-Date) - $started
        $perSec = if ($elapsed.TotalSeconds -gt 0) { $sync.Bytes / $elapsed.TotalSeconds } else { 0 }
        $pct = if ($pendingBytes -gt 0) { [Math]::Min(100, 100 * $sync.Bytes / $pendingBytes) } else { 0 }
        Write-Host ('  {0:N1}%  {1}/{2} 个  {3:N1} GB / {4:N1} GB  {5:N1} MB/s  失败 {6}' -f
            $pct, $sync.Done, $pending.Count, ($sync.Bytes / 1GB), ($pendingBytes / 1GB), ($perSec / 1MB), $sync.Failed) -ForegroundColor DarkGray
    }
}

$failed = 0
foreach ($run in $runs) {
    try { [void]$run.PS.EndInvoke($run.Handle) }
    catch { Write-Host "  分片异常：$($_.Exception.Message)" -ForegroundColor Yellow }
    finally { $run.PS.Dispose() }
}
$pool.Close()
$pool.Dispose()

# ---------------------------------------------------------------- 结果
$elapsed = (Get-Date) - $started
$index = foreach ($it in $items) {
    $exists = Test-Path -LiteralPath $it.LocalPath
    [pscustomobject]@{
        id         = $it.Id
        title      = $it.Title
        collection = $it.Collection
        type       = $it.Type
        url        = $it.Url
        file       = if ($exists) { $it.LocalPath } else { $null }
        sizeBytes  = $it.SizeBytes
        sha256     = $it.Sha256
        downloaded = $exists
    }
}
$index | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $OutDir 'index.json') -Encoding UTF8

Write-Host ''
Write-Host ('== 完成：成功 {0}，失败 {1}，用时 {2:hh\:mm\:ss}，约 {3:N1} GB ==' -f
    ($items.Count - $sync.Failed), $sync.Failed, $elapsed, ($sync.Bytes / 1GB)) -ForegroundColor Green
Write-Host ("   索引: {0}" -f (Join-Path $OutDir 'index.json')) -ForegroundColor DarkGray

if ($sync.Errors.Count -gt 0) {
    $failFile = Join-Path $OutDir 'failures.txt'
    $sync.Errors | Set-Content -LiteralPath $failFile -Encoding UTF8
    Write-Host ("   失败列表: {0}" -f $failFile) -ForegroundColor Yellow
    $sync.Errors | Select-Object -First 10 | ForEach-Object { Write-Host "   - $_" -ForegroundColor Yellow }
    Write-Host '   重新执行本脚本即可只补下失败的部分。' -ForegroundColor Yellow
}
