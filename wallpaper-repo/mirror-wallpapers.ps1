<#
.SYNOPSIS
    把 Sillune / Lume 的壁纸 CDN 原样镜像到本地，目录结构与线上完全一致。

.DESCRIPTION
    读取两份公开清单，把清单里出现的每一个 CDN 资源（原图/视频、缩略图、详情大图、
    视频预览片段）按 URL 路径原样落盘：

        <Root>\lume\wallpapers\official\manifest.json
        <Root>\lume\wallpapers\official\videos\<id>.mp4
        <Root>\lume\wallpapers\official\thumbnails\<id>.jpg
        <Root>\lume\wallpapers\official\hero-thumbnails\<id>.jpg
        <Root>\lume\wallpapers\official\previews\<id>-<hash>.mp4
        <Root>\lume\wallpapers\static\...   (images / thumbnails / hero-thumbnails)

    全部下载完成后，额外生成 manifest.local.json：把里面的 URL 全部改写成 -LocalBase
    指向的本地地址，供客户端切换到本地仓库时使用。

    下载由 curl.exe 完成（比 PowerShell 的 Invoke-WebRequest 稳），支持断点续传、
    失败重试、SHA-256 校验，多进程分片。中断后重跑同一条命令只会补没下完的。

.PARAMETER Root
    镜像根目录，默认是脚本所在目录下的 wallpaper-mirror。

.PARAMETER LocalBase
    生成 manifest.local.json 时使用的本地地址前缀，默认 http://127.0.0.1:8080

.PARAMETER Parallel
    并发下载进程数，默认 8。CDN 每连接都很慢，多开几个能明显快一点，但别太夸张。

.PARAMETER Limit
    只处理前 N 个资源，用于先跑一小批验证，默认 0 表示不限。

.PARAMETER SkipMedia
    只镜像清单、缩略图、详情大图和视频预览，不下原图/视频本体（用来先预览挑选）。

.PARAMETER SkipVerify
    跳过 SHA-256 校验。

.PARAMETER DryRun
    只打印计划，不下载。

.PARAMETER WorkerShard
    内部参数：分片 worker 模式，由主进程调用，不要手动使用。

.EXAMPLE
    .\mirror-wallpapers.ps1 -SkipMedia          # 先镜像缩略图/预览，体积小得多
    .\mirror-wallpapers.ps1                     # 全量镜像
#>
[CmdletBinding()]
param(
    [string]$Root = '',

    [string]$LocalBase = 'http://127.0.0.1:8080',

    [ValidateRange(1, 32)]
    [int]$Parallel = 8,

    [ValidateRange(0, 200000)]
    [int]$Limit = 0,

    [switch]$SkipMedia,
    [switch]$SkipVerify,
    [switch]$DryRun,

    # 可选的 CDN 节点固定。CDN 各节点速度差异极大（实测 96 KB/s ~ 4.8 MB/s），
    # 指定 IP 后所有下载都走这个节点；留空则用 DNS 轮询结果。
    [string]$PinIP = '',

    [string]$WorkerShard = ''
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
# Windows PowerShell 5.1 在 -File 启动时不保证 param 默认值里的 $PSScriptRoot 可用，
# 所以镜像根目录在这里兜底解析。worker 分支由主进程显式传 -Root，不会走到这里的问题路径。
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ScriptPath = $MyInvocation.MyCommand.Path
if (-not $Root) { $Root = Join-Path $ScriptDir 'wallpaper-mirror' }
$CdnHost = 'static.lumedesktop.com'
$CosHost = 'lume-12345-1444884137.cos.ap-nanjing.myqcloud.com'
$Manifests = [ordered]@{
    official = 'https://static.lumedesktop.com/lume/wallpapers/official/manifest.json'
    static   = 'https://static.lumedesktop.com/lume/wallpapers/static/manifest.json'
}

# ------------------------------------------------------------------ 分片 worker
if ($WorkerShard) {
    $curl = (Get-Command curl.exe -ErrorAction Stop).Source
    $tasks = Get-Content -LiteralPath $WorkerShard -Raw -Encoding UTF8 | ConvertFrom-Json
    $logPath = [System.IO.Path]::ChangeExtension($WorkerShard, '.log')
    $log = New-Object System.IO.StreamWriter($logPath, $true, (New-Object System.Text.UTF8Encoding($false)))
    $log.AutoFlush = $true

    foreach ($t in $tasks) {
        $dest = [string]$t.Path
        try {
            $dir = [System.IO.Path]::GetDirectoryName($dest)
            if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }

            # 已存在且大小吻合 -> 跳过
            if (Test-Path -LiteralPath $dest) {
                $len = (Get-Item -LiteralPath $dest).Length
                if ([int64]$t.Size -le 0 -or $len -eq [int64]$t.Size) { $log.WriteLine("SKIP $dest"); continue }
                Remove-Item -LiteralPath $dest -Force
            }

            $part = $dest + '.part'
            $ok = $false
            # 每轮最多 6 次；--speed-limit/--speed-time 让 curl 在连续 45 秒低于
            # 20 KB/s 时主动退出（exit 28），避免被 CDN 限速的连接把 worker 槽位
            # 永久占死。退出后下一轮会用 -C - 从 .part 断点继续。
            for ($attempt = 1; $attempt -le 6; $attempt++) {
                $resolveArgs = @()
                if ($PinIP) { $resolveArgs = @('--resolve', "static.lumedesktop.com:443:$PinIP") }
                # 脚本顶部是 $ErrorActionPreference='Stop'。此时原生命令一旦往 stderr
                # 写东西（curl 的 (22)/(28) 都写 stderr），PowerShell 会当成终止错误
                # 直接跳到 catch，导致下面的“大小吻合就收下 / 保留 .part 续传”判断
                # 全部被跳过——这一点在 2026-12-09 的重跑里实际踩到了。
                # 临时降为 Continue，让 curl 只用 $LASTEXITCODE 表达失败。
                $previousEap = $ErrorActionPreference
                try {
                    $ErrorActionPreference = 'Continue'
                    & $curl -sS -L --fail --retry 1 --retry-delay 3 -C - @resolveArgs `
                        --connect-timeout 20 --speed-limit 20480 --speed-time 45 --max-time 1800 `
                        -o $part ([string]$t.Url) 2>$null
                    $code = $LASTEXITCODE
                }
                finally {
                    $ErrorActionPreference = $previousEap
                }
                if ($code -eq 0) { $ok = $true; break }

                # 22/33：多半是 .part 已经完整（续传请求越界），大小对得上就直接收下
                if (Test-Path -LiteralPath $part) {
                    $plen = (Get-Item -LiteralPath $part).Length
                    if ([int64]$t.Size -gt 0 -and $plen -eq [int64]$t.Size) {
                        Move-Item -LiteralPath $part -Destination $dest -Force
                        $ok = $true
                        break
                    }
                    # 416（curl 33）说明 .part 的续传起点已经越界，只能删掉重下。
                    # 其它 HTTP 错误（22，例如 CDN 偶发 500）不代表 .part 坏了，
                    # 保留它下一轮还能续传；过早删除会把几十 MB 的进度白扔掉。
                    if ($code -eq 33) { Remove-Item -LiteralPath $part -Force }
                }
                # 28（超时/太慢）保留 .part，退避后继续续传
                Start-Sleep -Seconds ([Math]::Min(20, 3 * $attempt))
            }

            if (-not $ok) { $log.WriteLine("FAIL $dest | curl=$code"); continue }

            if (Test-Path -LiteralPath $part) { Move-Item -LiteralPath $part -Destination $dest -Force }

            if ([int64]$t.Size -gt 0 -and (Get-Item -LiteralPath $dest).Length -ne [int64]$t.Size) {
                Remove-Item -LiteralPath $dest -Force
                $log.WriteLine("FAIL $dest | size mismatch")
                continue
            }

            if (-not $SkipVerify -and $t.Sha256) {
                $hash = (Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash.ToLowerInvariant()
                if ($hash -ne ([string]$t.Sha256).ToLowerInvariant()) {
                    Remove-Item -LiteralPath $dest -Force
                    $log.WriteLine("FAIL $dest | sha256")
                    continue
                }
            }

            $log.WriteLine("OK $dest")
        }
        catch {
            $log.WriteLine("FAIL $dest | $($_.Exception.Message)")
        }
    }
    $log.Close()
    return
}

# ------------------------------------------------------------------ 收集任务
Write-Host '== 读取清单 ==' -ForegroundColor Cyan
$taskDir = Join-Path $Root '_tasks'
New-Item -ItemType Directory -Force -Path $taskDir | Out-Null

$seen = @{}
$tasks = New-Object System.Collections.Generic.List[object]

# Windows 文件名不允许 : * ? " < > | 。统一换成下划线：下划线是 ASCII 字符，
# 在 URL 里无需百分号转义，也不会和 UTF-8 文件名产生编码歧义；serve-wallpaper-mirror.ps1
# 对请求路径用同一套规则还原。改成全角冒号会让本地 URL 出现 %EF%BC%9A，客户端
# 下载/缓存路径更容易出问题，所以这里不用全角字符。
function ConvertTo-SafeFileNameSegment {
    param([string]$Segment)
    return ($Segment -replace '[:*?"<>|]', '_')
}

function Add-Asset {
    param($Url, [string]$Collection, [int64]$Size, [string]$Sha, [bool]$IsMedia)

    if (-not $Url) { return }
    $value = [string]$Url
    if ($value -like 'http://*') { $value = 'https://' + $value.Substring(7) }
    if ($SkipMedia -and $IsMedia) { return }
    if ($seen.ContainsKey($value)) { return }

    $uri = $null
    if (-not [Uri]::TryCreate($value, [UriKind]::Absolute, [ref]$uri)) { return }
    if ($uri.Host -ne $CdnHost -and $uri.Host -ne $CosHost) { return }

    # 清单里的 URL 可能把冒号写成 %3A（如 demon-slayer:-kimetsu-....jpg），
    # UnescapeDataString 解码后才会暴露出 Windows 非法字符，必须按“解码后的段”替换。
    $relative = [Uri]::UnescapeDataString($uri.AbsolutePath).TrimStart('/')
    if (-not $relative.StartsWith('lume/')) { return }
    $segments = $relative -split '/' | ForEach-Object { ConvertTo-SafeFileNameSegment $_ }
    $local = Join-Path $Root (($segments -join '\'))

    $seen[$value] = $true
    $tasks.Add([pscustomobject]@{
            Url        = $value
            Path       = $local
            Size       = $Size
            Sha256     = [string]$Sha
            Collection = $Collection
            IsMedia    = $IsMedia
        })
}

foreach ($name in $Manifests.Keys) {
    $url = $Manifests[$name]
    $resp = Invoke-WebRequest -Uri $url -UseBasicParsing -TimeoutSec 300
    $bytes = $resp.RawContentStream.ToArray()
    $text = [System.Text.Encoding]::UTF8.GetString($bytes)

    $destManifest = Join-Path $Root "lume\wallpapers\$name\manifest.json"
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destManifest) | Out-Null
    [System.IO.File]::WriteAllBytes($destManifest, $bytes)
    $seen["https://$CdnHost/lume/wallpapers/$name/manifest.json"] = $true

    $manifest = $text | ConvertFrom-Json
    $count = 0
    foreach ($record in $manifest.wallpapers) {
        $count++
        Add-Asset -Url $record.downloadUrl -Collection $name -Size ([int64]$record.sizeBytes) -Sha $record.sha256 -IsMedia $true
        Add-Asset -Url $record.mediaUrl -Collection $name -Size ([int64]$record.sizeBytes) -Sha $record.sha256 -IsMedia $true
        Add-Asset -Url $record.fullImageUrl -Collection $name -Size ([int64]$record.sizeBytes) -Sha $record.sha256 -IsMedia $true
        Add-Asset -Url $record.imageUrl -Collection $name -Size ([int64]$record.sizeBytes) -Sha $record.sha256 -IsMedia $true
        Add-Asset -Url $record.thumbnailUrl -Collection $name -Size ([int64]$record.thumbnailSizeBytes) -Sha $record.thumbnailSha256 -IsMedia $false
        Add-Asset -Url $record.previewThumbnailUrl -Collection $name -Size ([int64]$record.thumbnailSizeBytes) -Sha $record.thumbnailSha256 -IsMedia $false
        Add-Asset -Url $record.heroThumbnailUrl -Collection $name -Size ([int64]$record.heroThumbnailSizeBytes) -Sha $record.heroThumbnailSha256 -IsMedia $false
        Add-Asset -Url $record.previewUrl -Collection $name -Size 0 -Sha '' -IsMedia $false
    }
    Write-Host ("  {0}: {1} 条记录，当前累计 {2} 个资源" -f $name, $count, $tasks.Count) -ForegroundColor DarkGray
}

if ($Limit -gt 0 -and $tasks.Count -gt $Limit) {
    $tasks = $tasks.GetRange(0, $Limit)
}

$totalBytes = ($tasks | Measure-Object -Property Size -Sum).Sum
Write-Host ''
Write-Host ('== 计划镜像 {0} 个资源，已知总体积 {1:N1} GB ==' -f $tasks.Count, ($totalBytes / 1GB)) -ForegroundColor Cyan
Write-Host ("   镜像根目录 : {0}" -f $Root) -ForegroundColor DarkGray
Write-Host ("   本地地址   : {0}" -f $LocalBase) -ForegroundColor DarkGray

if ($DryRun) {
    $tasks | Select-Object -First 40 | ForEach-Object { '{0,10:N0} KB  {1}' -f ($_.Size / 1KB), $_.Path }
    return
}

# ------------------------------------------------------------------ 分片启动
Write-Host ''
Write-Host '== 启动下载进程 ==' -ForegroundColor Cyan
$shardCount = [Math]::Min($Parallel, $tasks.Count)
$buckets = New-Object System.Collections.ArrayList
for ($i = 0; $i -lt $shardCount; $i++) { [void]$buckets.Add((New-Object System.Collections.ArrayList)) }

# 按体积贪心分配，避免某个分片全是大视频。用累计和数组做，别每次重算（O(n²) 在
# 两万多个文件时要跑十几分钟）。
$ordered = $tasks | Sort-Object -Property @{ Expression = { [int64]$_.Size }; Descending = $true }
$load = New-Object 'int64[]' $shardCount
foreach ($t in $ordered) {
    $min = 0
    for ($i = 1; $i -lt $shardCount; $i++) { if ($load[$i] -lt $load[$min]) { $min = $i } }
    [void]$buckets[$min].Add($t)
    $load[$min] += $(if ([int64]$t.Size -gt 0) { [int64]$t.Size } else { 300000 })
}
$ordered = $null

$procIds = @()
$logPaths = @()
for ($i = 0; $i -lt $shardCount; $i++) {
    $shardPath = Join-Path $taskDir ("shard-{0}.json" -f $i)
    $buckets[$i] | ConvertTo-Json -Depth 3 | Set-Content -LiteralPath $shardPath -Encoding UTF8
    $logPath = [System.IO.Path]::ChangeExtension($shardPath, '.log')
    if (Test-Path -LiteralPath $logPath) { Remove-Item -LiteralPath $logPath -Force }
    $logPaths += $logPath

    # PowerShell 5.1 的 Start-Process -ArgumentList 不接受空字符串元素，
    # 所以 -PinIP 为空时不要把参数塞进数组（否则启动分片直接抛 ParameterBindingValidationException）。
    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $ScriptPath, '-WorkerShard', $shardPath, '-Root', $Root)
    if ($PinIP) { $argList += @('-PinIP', $PinIP) }
    if ($SkipVerify) { $argList += '-SkipVerify' }
    $p = Start-Process -FilePath 'powershell.exe' -ArgumentList $argList -PassThru -WindowStyle Hidden
    $procIds += $p.Id
    Write-Host ("   分片 {0}: {1} 个文件" -f $i, $buckets[$i].Count) -ForegroundColor DarkGray
}

# ------------------------------------------------------------------ 等待 + 进度
$started = Get-Date
$lastReport = Get-Date
$doneTotal = 0
$failedTotal = 0
while ($true) {
    Start-Sleep -Seconds 10
    $alive = @($procIds | Where-Object { Get-Process -Id $_ -ErrorAction SilentlyContinue }).Count

    $done = 0; $failed = 0
    foreach ($lp in $logPaths) {
        if (-not (Test-Path -LiteralPath $lp)) { continue }
        $lines = Get-Content -LiteralPath $lp -ErrorAction SilentlyContinue
        $done += @($lines | Where-Object { $_ -like 'OK *' -or $_ -like 'SKIP *' }).Count
        $failed += @($lines | Where-Object { $_ -like 'FAIL *' }).Count
    }
    $doneTotal = $done; $failedTotal = $failed

    if (((Get-Date) - $lastReport).TotalMinutes -ge 5 -or $alive -eq 0) {
        $lastReport = Get-Date
        $elapsed = (Get-Date) - $started
        $pct = if ($tasks.Count -gt 0) { 100 * $doneTotal / $tasks.Count } else { 0 }
        Write-Host ('  {0,5:N1}%  {1}/{2} 个  失败 {3}  已跑 {4:N1} 小时  进程 {5}' -f
            $pct, $doneTotal, $tasks.Count, $failedTotal, $elapsed.TotalHours, $alive) -ForegroundColor DarkGray
    }
    if ($alive -eq 0) { break }
}

# ------------------------------------------------------------------ 生成本地清单
Write-Host ''
Write-Host '== 生成本地清单 ==' -ForegroundColor Cyan
foreach ($name in $Manifests.Keys) {
    $source = Join-Path $Root "lume\wallpapers\$name\manifest.json"
    if (-not (Test-Path -LiteralPath $source)) { continue }
    $text = Get-Content -LiteralPath $source -Raw -Encoding UTF8
    $local = $text.Replace("https://$CdnHost/", "$LocalBase/").Replace("http://$CdnHost/", "$LocalBase/").Replace("https://$CosHost/", "$LocalBase/")
    if ($local -ne $text) {
        # 磁盘文件名已按 ConvertTo-SafeFileNameSegment 换成下划线，本地清单必须同步：
        # URL 里的 %3A 直接改成下划线；fileName/relativePath 这类字段里的字面冒号也改掉。
        # 否则只有 serve-wallpaper-mirror.ps1 能还原，换成 nginx/Python 静态服务会 404。
        $local = $local.Replace('%3A', '_').Replace('%3a', '_')
        $local = [regex]::Replace($local, '("(?:fileName|relativePath|remotePath|thumbnailFileName|heroThumbnailFileName|thumbnailPath|heroThumbnailPath)"\s*:\s*")([^"]*)', {
                param($match)
                $safeValue = [regex]::Replace($match.Groups[2].Value, '[:*?"<>|]', '_')
                return $match.Groups[1].Value + $safeValue
            })
        $parsed = $local | ConvertFrom-Json
        $parsed | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath (Join-Path $Root "lume\wallpapers\$name\manifest.local.json") -Encoding UTF8
        Write-Host ("   {0}\lume\wallpapers\{1}\manifest.local.json" -f $Root, $name) -ForegroundColor DarkGray
    }
}

$elapsed = (Get-Date) - $started
Write-Host ''
Write-Host ('== 结束：成功/跳过 {0}，失败 {1}，用时 {2:N1} 小时 ==' -f $doneTotal, $failedTotal, $elapsed.TotalHours) -ForegroundColor Green
if ($failedTotal -gt 0) {
    Write-Host '   有失败项，重跑同一条命令会只补失败和未完成的部分。' -ForegroundColor Yellow
}
Write-Host ("   日志目录: {0}" -f $taskDir) -ForegroundColor DarkGray
