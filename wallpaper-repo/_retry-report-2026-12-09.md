# 壁纸镜像修复与重跑报告（2026-12-09）

## 结论摘要

- 原失败 **285** 项已全部处理：282 项通过抢救/续传补齐，剩余 3 项经主人确认后，**按 CDN 实际内容更正清单 sha256**，文件已重新下载并校验通过，最终 **285/285 全部可用**。
- 其中 175 个「文件名含冒号」的失败项**没有重新走网络**：数据其实已经完整写进了 NTFS 备用数据流（ADS），本轮把它们原样抢救成了正常文件，并逐个通过清单 SHA-256 校验。
- 重跑本身只用了约 2 分半：24,705 个任务里 24,702 个「成功/跳过」，失败 3；`.part` 临时文件从 103 个降到 **0** 个。
- 3 条哈希更正后的补下（84 MB）单独执行，未再跑全量脚本。
- 镜像最终：**24,710 个文件 / 约 82.06 GB**（含 2 份 manifest.json、2 份 manifest.local.json、1 个 0 字节 ADS 载体文件）；实际资源 **24,705** 个。
- 已按主人授权提交本次脚本与清单改动（不含任何壁纸数据、`.part`、备份、ADS 载体或临时日志，也不 push、不建 release）；`wallpaper-repo/` 整体仍在 `.gitignore` 中，提交时只对白名单文件做了 `git add -f`。

---

## 一、脚本与本地清单改动

改动文件：`wallpaper-repo/mirror-wallpapers.ps1`
备份目录：`wallpaper-repo/_backup-2026-12-09/`（原脚本、原 serve 脚本、两份旧 manifest.local.json）
`serve-wallpaper-mirror.ps1` 未改动。

### 1. 文件名非法字符映射（至少冒号，含 `* ? " < > |`）

- 新增 `ConvertTo-SafeFileNameSegment`，统一把 `[:*?"<>|]` 替换为 `_`；
  `Add-Asset` 与本地清单生成都调用它，避免两处规则漂移。
- 清单里的冒号是百分号编码的（`%3A`），必须先用 `[Uri]::UnescapeDataString` 解码再替换，
  否则替换规则对 `demon-slayer%3Akimetsu...` 根本不生效。
- **没有采用全角「：」或「-」**：下划线是 ASCII，本地 URL 不需要百分号转义，也不会和现有的
  UTF-8 文件名产生编码歧义；全角冒号会在本地 URL 里变成 `%EF%BC%9A`，客户端下载/缓存路径更容易出问题。
  映射规则可逆、可解释：`:` → `_`，其余字符原样保留。

### 2. 本地清单（manifest.local.json）同步

生成 `manifest.local.json` 时在原有「替换主机前缀」之后追加两步：

- 全局把 URL 里的 `%3A` 改成 `_`（两份清单里 `%3A` 全部出现在 `lume/` 文件 URL 中，已核对）；
- 把 `fileName`、`relativePath`、`remotePath`、`thumbnailFileName`、`heroThumbnailFileName`、
  `thumbnailPath`、`heroThumbnailPath` 这些**文件名字段**里的字面非法字符也改成 `_`。
- `category`、`name`、`tags` 等业务字段保持原样（`category` 里的冒号不是文件路径）。

这样本地清单里的 URL 与磁盘文件名一一对应，**不依赖 serve 脚本的还原逻辑**，换成 nginx / Python 静态服务也能直接访问。

### 3. 顺带修掉的两个真实 bug（本轮实际踩到）

1. **`Start-Process -ArgumentList` 不接受空字符串**：原代码无条件把 `-PinIP $PinIP` 放进参数数组，
   `$PinIP` 默认为空，PowerShell 5.1 直接抛 `ParameterBindingValidationException`，分片一个都起不来。
   已改为仅在 `$PinIP` 非空时才追加该参数。
2. **`$ErrorActionPreference='Stop'` 下 curl 的 stderr 会被当成终止错误**：curl 的 `(22)`/`(28)`
   都会写 stderr，脚本直接跳到 `catch`，导致「`.part` 大小与清单一致就收下」「保留 `.part` 续传」
   这些判断全部被跳过——这正是 103 个 `.part` 明明已经下完、却一直被记为 FAIL 的根因。
   已在调用 curl 前后临时把 `$ErrorActionPreference` 降为 `Continue`，用 `$LASTEXITCODE` 判断失败。
   同时把「HTTP 错误（22）就删 `.part`」改为**只在 416/curl 33 时删**，避免偶发 500 把几十 MB 进度白扔掉。

---

## 二、175 个冒号文件名：从 NTFS ADS 抢救

### 发现

旧脚本把 `demon-slayer:-kimetsu-...jpg` 当成 Windows 路径，Windows 实际解释为
「`demon-slayer` 文件的**备用数据流** `-kimetsu-...jpg`」。于是 175 张图的数据全部写在同一个
**0 字节文件** `static/images/demon-slayer` 的 176 条 ADS 流里（多出的 1 条是重复尝试），
主文件本身是 0 字节，表面上像「下载失败」。

### 处理

- 新增可复现脚本：`wallpaper-repo/_recover-ads-streams.ps1`
  （只读取 ADS、另存为正常文件，**不删除、不修改原 ADS**）。
- 结果：**176/176 条流长度与清单 `sizeBytes` 完全一致，SHA-256 全部匹配**，
  写成 `demon-slayer_-kimetsu-...jpg/png`；其中 175 条对应失败清单，另 1 条
  （`...-12128.jpg`）是同一载体上的重复尝试，校验同样通过。
  175 个失败文件全部补齐，未重新下载。
- 原 0 字节载体文件 `demon-slayer` 及其 176 条 ADS **仍保留**（按要求不删除）；
  占用约 **0.90 GB**，确认无误后可由主人决定是否清理。

---

## 三、重跑统计

执行命令（与任务要求同一条脚本，沿用原并发 12）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File mirror-wallpapers.ps1 -Parallel 12
```

日志：`_run-retry2-2026-12-09.log`（最终轮）、`_run-retry-2026-12-09.log`（首次启动即暴露参数 bug 的那轮）

| 项目 | 数值 |
|---|---|
| 任务总数 | 24,705 |
| 成功/跳过 | 24,702 |
| 失败 | 3 |
| 重跑耗时 | 约 2.5 分钟（脚本日志显示 0.0 小时） |
| 本轮真正联网下载 | 7 个（外加 burned-roses 下载后被 SHA 否决） |
| 其余补齐项 | 从已存在的完整 `.part` 归位 |
| `.part` 临时文件 | 任务开始时 103 个 → 结束时 **0 个** |
| 资源总数 | 24,702（该轮结束时） |
| 文件总数 | 24,707（该轮结束时，含 4 份清单、1 个 ADS 载体） |
| 总体积 | 81.97 GB（该轮结束时） |

全量重跑结束后资源为 24,702 个。经主人确认更正 3 条哈希并单独补下 3 个视频后，
最终资源 **24,705** 个、文件 **24,710** 个、体积 **82.06 GB**。

补充说明：中途第一次启动暴露了上面的 EAP 缺陷，立即停止并修复；该轮里约有十几个不完整 `.part`
被旧逻辑的「22 就删」分支删掉（103 → 88，无法逐个区分是已完成还是被删），最终轮都已重新补齐，
结束后 `.part` 为 0。

---

## 四、原始 285 项的最终去向

| 原始失败原因 | 数量 | 最终结果 |
|---|---|---|
| 文件名含冒号（jpg 144、png 31） | 175 | **175 全部补齐**（ADS 抢救，SHA 全部通过） |
| CDN 速度过慢（curl 28） | 96 | **96 全部补齐**（`burned-roses.mp4` 哈希更正后通过校验） |
| 连接超时（curl 28） | 10 | **10 全部补齐** |
| SHA-256 校验不一致 | 2 | **2 全部补齐**（哈希按 CDN 实际内容更正后通过校验） |
| 其它（连接重置 / HTTP 500） | 2 | **2 全部补齐**（`dark-souls-ashen-one.mp4`、`spider-man-across-the-spider-verse-logo.mp4`） |
| **合计** | **285** | **285 全部补齐，0 遗留** |

---

## 五、3 条 mp4 的 sha256 更正与验证

这 3 项都满足「下载完整、文件大小与清单完全一致」，但 SHA-256 与**上游清单**不一致；
每个文件都**独立重新下载了两次，两次哈希完全一致**，HTTP 与 HTTPS 结果也一致，排除传输损坏：

| 文件 | sizeBytes | 原清单 sha256（上游记录） | 更正后 sha256（2026-12-09 按 CDN 实际内容） |
|---|---|---|---|
| `official/videos/burned-roses.mp4` | 34,297,177 | `5695125220a8dd11dfb139583977fb2da7321f1b937f350f3cd752fa1fc083b8` | `a90497eba4da8734eea4d00a7aacc670a9742ee34f6ffacd498a1753fecd3d9d` |
| `official/videos/ayaka-train.mp4` | 30,643,830 | `5f04e60f56b553899fe6b21c5f7776ef2d8efbdaaf4b1a2249397bb69b20967f` | `f5cc9b6cb8c8bda146366ad5908261c86683a1a7fd2b7ed8ecf13cd061bc1fbe` |
| `official/videos/sleeping-fox.mp4` | 19,146,980 | `7f71b53e2cf7eec3bbba81e298087abf705a2683639344b7b931f65610cfbdf8` | `6d5316b06d0a9470e0175c2c9ec0f85b93ef919bf1bd8246123ef26a2b892e86` |

服务器返回的 `Last-Modified` 分别是 2026-07-05 / 2026-07-22，早于清单元数据时间（2026-09-14），
但上游清单 sha256 与 CDN 实际内容对不上。结论：**上游 `manifest.json` 里这 3 条的 sha256 已过期或生成错误，
CDN 当前提供的文件是稳定且完整的**。

处理（已获主人确认）：

1. 将 `official/manifest.json` 与 `official/manifest.local.json` 里这 3 条的 sha256
   改为 CDN 实际文件的哈希（**2026-12-09 实测两次一致**，原值为上游清单记录）；
2. 重新下载这 3 个视频到 `wallpaper-mirror/lume/wallpapers/official/videos/`，
   大小与清单一致，SHA-256 与新清单值逐一匹配；
3. 两份本地清单共 47,022 条 URL（其中 official 2,394 条）重新核对，**0 条无法解析**。

注意事项：`mirror-wallpapers.ps1` 每次运行都会重新拉取上游 `manifest.json`，
会把这 3 条哈希覆盖回上游旧值。若后续重跑出现这 3 项 SHA 失败，需要重新应用本节更正
（或由上游更新清单）。这是本地镜像有意保留「原样镜像」语义带来的取舍。

---

## 六、验证记录

1. **本地服务访问新文件名**：启动 `serve-wallpaper-mirror.ps1 -Port 18080` 实测
   - 新文件名 URL：`/lume/wallpapers/static/images/demon-slayer_-kimetsu-no-yaiba-26570.jpg` → **200**，6,610,744 字节，SHA-256 与清单一致；
   - 旧冒号 URL（`%3A`）：同样 **200**、同一哈希（服务端保留兼容还原）。
2. **清单与磁盘一致性**：解析两份 `manifest.local.json`，共 47,022 条 URL，
   文件名中非法字符 **0** 条，无法对应到磁盘文件的 **0** 条。
3. **175 个抢救文件**：逐个与清单 `sizeBytes` 比对，175/175 一致；写入时已逐个做 SHA-256 校验。
4. **3 个哈希更正文件**：`burned-roses.mp4` / `ayaka-train.mp4` / `sleeping-fox.mp4`
   大小与清单一致，重新计算结果与更正后的清单 sha256 **逐一相等**。
5. **`.part` 清理**：`wallpaper-mirror` 下当前 `.part` 数量为 **0**。
6. **脚本语法**：PowerShell Parser 校验通过；单任务 worker 模式实测能把完整 `.part` 正确归位为正式文件。

---

## 七、文件、提交与回滚

- 修改：`mirror-wallpapers.ps1`、`wallpaper-mirror/lume/wallpapers/official/manifest.json`、
  `wallpaper-mirror/lume/wallpapers/official/manifest.local.json`
- 新增：`_recover-ads-streams.ps1`（ADS 抢救，可重复执行；写入前先做 SHA-256 校验）
- 备份：`_backup-2026-12-09/mirror-wallpapers.ps1`、`serve-wallpaper-mirror.ps1`、
  `official-manifest.local.json`、`static-manifest.local.json`、
  `official-manifest.pre-sha-fix.json`、`official-manifest.local.pre-sha-fix.json`
- 日志：`_run-retry-2026-12-09.log`、`_run-retry2-2026-12-09.log`
- 提交范围：仅 `mirror-wallpapers.ps1`、两份 official 清单、`_recover-ads-streams.ps1`、
  本报告；**不包含** `wallpaper-mirror` 下的壁纸数据、`.part`、`_backup-2026-12-09`、
  ADS 载体或临时日志。未 push、未创建 release。
- 回滚方式：用 `_backup-2026-12-09/` 中的备份覆盖对应脚本/清单即可；已下载文件不受影响。
- 未删除任何 `wallpaper-mirror` 下的已下载文件；原 ADS 数据保留（约 0.90 GB，确认后可单独清理）。
