# 路线 A 实施任务书：为 Sillune 新增通用 Web 壁纸类型

> 状态：计划稿，未开工
> 日期：2026-12-09
> 适用范围：`native-rebuild/`（Sillune 1.1.5，AGPL-3.0）
>
> 用途：可整篇交给实现 Agent 执行。包含代码基线、硬约束、分阶段任务与验收标准。

---

## 0. 任务一句话

在 Sillune 桌面客户端中新增**通用 Web 壁纸**能力：允许把一个本地 HTML 页面（或本地 URL）渲染到桌面 WorkerW 图层，作为动态壁纸运行；不内置、不复制任何第三方壁纸项目的代码或素材。

参考验证页面：HALOFLUX Magpie Edition 的 `lab.html?magpie=1`（仅用于本机手动验证，**不得提交进仓库**）。

## 1. 背景

Sillune 当前的壁纸管线只支持图片和视频（mpv 播放），没有 HTML/Web 类型，也不识别 Wallpaper Engine 的 `project.json`。目标是让 Sillune 具备"托管任意本地网页壁纸"的通用能力，从而可以运行由本机 Magpie 遥测驱动的可视化页面（页面自己访问 `127.0.0.1:17425`，Sillune 不需要理解 Magpie）。

## 2. 硬约束（必须遵守）

1. **许可**：Sillune 是 AGPL-3.0；HALOFLUX 及其衍生版是 PolyForm Noncommercial 1.0.0。**禁止**把 HALOFLUX 的代码、素材、构建产物加入仓库或安装包。本任务只实现通用 Web 托管能力。
2. **提交纪律**：未经用户明确指令，**不得** `git commit` / `push` / 建 tag / 开 PR。完成后只报告改动清单与 diff 概况。
3. **改动最小化**：只改本任务必需的文件，不顺手重排 import、不格式化未触及代码、不升级无关依赖。
4. **不加依赖**：复用仓库已有的 WebView2 SDK（1.0.2903.40）和现有窗口/服务模式，不引入新的浏览器控件或 npm 包。
5. **安全默认关闭**：Web 内容视为不可信输入，禁止向页面暴露任何 native host object。
6. **测试页自建**：集成测试用 `tests/fixtures/web/` 下自写的极小 HTML，不提交任何第三方壁纸文件。

## 3. 代码基线（已核实）

仓库：`D:\project_github\Lumedesktop`，源码在 `native-rebuild/`，当前版本 1.1.5。

| 关注点 | 位置 / 事实 |
|---|---|
| 壁纸类型 | `core/wallpaper/catalog.h:10` — `enum class MediaKind { Image, Video }` |
| 播放接口 | `core/wallpaper/wallpaper_types.h` — `IMpvController`（Start/Command/Stop/Recover） |
| 壁纸服务 | `core/wallpaper/wallpaper_service.{h,cpp}` — 按 displayId 管理状态 |
| 会话/actor | `apps/shell/wallpaper_session.{h,cpp}`（约 1336 行）— 恢复、播放、暂停、全屏遮挡、资源监控 |
| 桌面层挂载 | `platform/windows/mpv_process_controller.cpp:196-218, 521-577` — 查 `Progman/WorkerW`、`FindDesktopParent()`、`kHostClass` 宿主窗口 |
| 全屏遮挡检测 | `apps/shell/wallpaper_session.h` — `WallpaperDisplayCovered()` / `WallpaperDisplayCoveredNative()` |
| 导入校验 | `core/wallpaper/library.cpp:301` — 仅图片/视频扩展名 |
| 页面协议 | `core/ui/wallpaper_page_protocol.h` — `WallpaperAction` + JSON 解析 |
| 壁纸 UI | `ui/pages.js:47` — kind 选项只有 video/image |
| WebView2 现有用法 | `platform/windows/webview_page_window.{h,cpp}`、`platform/windows/webview2_runtime.{h,cpp}` |
| 构建 | CMake + Ninja，MSVC 14.44，WebView2 SDK 由 CMake 拉取 |
| 单测 | `tests/unit/`，C++ 直接 `main()` + `Expect(bool, why)`，由 `tests/unit/CMakeLists.txt` 注册 |
| 冲突检测 | `apps/shell/diagnostic_report.cpp:400` 已把 `wallpaper64.exe` / `lively.exe` 列为第三方桌面程序 |

## 4. 设计

### 4.1 数据模型

```cpp
enum class MediaKind { Image, Video, Web };
```

- **只允许本地导入产生 Web 条目**；官方目录清单（`official/static manifest`）仍然只接受 image/video，解析到未知 kind 时拒绝，避免 CDN 内容变成可执行页面。
- `LibraryEntry.localPath` 指向本地 `index.html` 的绝对路径（始终位于库根目录之下，加载时重新校验）。
- 序列化 kind 字符串：`"web"`。
- 导入时复制**整个文件夹**到库目录，并做限制：
  - 最大 256 MB、最多 2000 个文件；
  - 拒绝符号链接/junction、拒绝路径穿越（`..`）、拒绝绝对路径条目；
  - 文件夹必须包含 `index.html`（不区分大小写），否则拒绝并返回明确错误码。

### 4.2 控制器

照 `IMpvController` 的形态新增，不修改视频路径的行为：

```cpp
class IWebWallpaperController {
public:
    virtual ~IWebWallpaperController() = default;
    virtual bool Start(std::uint64_t displayId, const std::string& entryPath) = 0;
    virtual bool Command(std::uint64_t displayId, MpvCommand command) = 0; // Pause/Resume
    virtual bool Navigate(std::uint64_t displayId, const std::string& path) = 0; // 可选
    virtual void Stop(std::uint64_t displayId) = 0;
    virtual bool Recover(std::uint64_t displayId) = 0;
};
```

内部：

- 每个显示器一个宿主窗口 + 一个 WebView2 Controller；
- 所有显示器共享**同一个 WebView2 Environment**，限制进程数；
- 宿主窗口沿用 mpv 的桌面层模式：`WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`，不接收鼠标，父窗口通过 `FindDesktopParent()` 挂到 `WorkerW/Progman`；
- Explorer 重启、桌面层被隐藏、显示器拓扑变化时，重新查找父窗口并恢复（参考 mpv 的 `Recover` 路径）。

### 4.3 Session 集成

`WallpaperSession` 的分派点加第三个分支：

```cpp
if (entry.item.kind == MediaKind::Web) {
    webController->Start(displayId, entry.localPath);
} else if (entry.item.kind == MediaKind::Video) {
    controller->Start(displayId, entry.localPath);
} else {
    // 图片：保持现有原生绘制
}
```

必须复用现有能力，不另写一套：

- `Restore()` 恢复上次的 Web 壁纸；
- `SetGameIdle` / `SetBalancedMode`：视频的 30fps 平衡模式同样适用于 Web；
- 全屏遮挡：`WallpaperDisplayCoveredNative()` 为 true 时暂停；
- 资源监控：把 WebView2 子进程纳入 `wallpaper_resource_monitor`，否则内存/CPU 统计会漏；
- `Shutdown()` 确保 Controller 关闭、宿主窗口销毁、无残留 `msedgewebview2.exe`。

### 4.4 暂停语义

不要只靠隐藏窗口，WebView2 仍可能继续渲染。暂停时同时做：

1. `Controller->put_IsVisible(FALSE)`；
2. 通过 `ExecuteScript` 设置 `window.__SILLUNE_PAUSED__ = true` 并派发 `sillune:pause` 事件；
3. 恢复时反向执行。

页面是否响应事件由页面自己决定；即使不响应，第 1 步也能显著降载。测试页需要实现最小响应逻辑。

### 4.5 安全策略（产品级必须）

WebView2 设置：

- `AreDefaultContextMenusEnabled = false`
- `AreDevToolsEnabled = false`（Release）
- `IsStatusBarEnabled = false`、`IsZoomControlEnabled = false`
- `IsBuiltInErrorPageEnabled = false`
- `NewWindowRequested`：一律取消
- `NavigationStarting`：只允许初始 `file://` 文档及其同目录子资源；禁止跳转到 `http/https`（除非未来显式做白名单）
- `PermissionRequested`：一律拒绝
- 下载：取消
- 不调用 `AddHostObjectToScript` / `add_WebMessageReceived` 暴露 native 能力（MVP 完全不需要桥）
- UserDataFolder 放在 `%LOCALAPPDATA%\Sillune\web-wallpaper\`，不与主 UI 的 WebView2 混用

### 4.6 加载方式与 CORS

- MVP 用 `file:///.../index.html?magpie=1` 直接导航。`file://` 的 origin 是 `null`，恰好落在 Magpie 采集器 `magpie-telemetry.mjs` 的 CORS 白名单里（它放行 `null` / `file://` / localhost）。
- **不要**用 `SetVirtualHostNameToFolderMapping`：那会得到 `https://...` origin，采集器会返回 403。
- 页面访问 `http://127.0.0.1:17425` 属于 file:// → http 的本地请求，WebView2 默认允许；若被拦，检查是否有额外的网络策略，不要改成远端代理。

### 4.7 音频

- 默认静音（`IsMuted = true`），提供设置项再放开；
- WebView2 可能阻止无用户手势的自动播放；HALOFLUX 本身有"点击播放"逻辑，不需要额外注入；
- 暂停/停止时必须静音，避免遮挡后仍有声音。

### 4.8 页面协议与 UI

MVP 需要的最小动作：

- `WallpaperAction::ImportWeb`：打开文件夹选择器，导入含 `index.html` 的目录；
- 现有 `Import` 保持文件语义不变；
- `HandleDroppedFiles` 识别目录拖入；
- `ui/pages.js` 的筛选与类型标签加 `web`（"网页壁纸 / Web"）；
- 详情/卡片显示来源为"本地"。

设置桥（`postMessage` 传原生属性）**不在 MVP**；页面用 URL query 或自身 localStorage 即可。

## 5. 分阶段任务与验收

### P0 技术验证（约 0.5 天）

1. 按 `BUILDING.md` 构建当前版本；
2. 写一个最小原型：WebView2 宿主窗口挂到 `WorkerW`，加载 `tests/fixtures/web/index.html`；
3. 验证：窗口在桌面图标之下、图标可点击、Explorer 重启后能恢复、退出后无残留进程；
4. 用 HALOFLUX `lab.html?magpie=1` 做一次手动加载，确认能取到 17425 的数据、画面正常。

**验收**：原型能稳定显示 10 分钟；指针事件不落到 Web 窗口；任务管理器无孤儿 `msedgewebview2.exe`。

### P1 数据模型与导入（约 0.5–1 天）

- `MediaKind::Web`、序列化、官方清单拒绝 Web；
- 文件夹导入 + 大小/文件数/路径穿越/符号链接校验；
- 单测：
  - kind 往返序列化；
  - 含 `index.html` 通过、缺失拒绝；
  - `../` 与符号链接拒绝；
  - 超限拒绝且不留下半成品目录。

**验收**：`tests/unit` 全绿；导入失败有明确错误码，不产生脏数据。

### P2 控制器与桌面宿主（约 1–2 天）

- `IWebWallpaperController` + WebView2 实现；
- 共享 Environment、每显示器一个 Controller；
- 桌面层挂载、恢复、DPI/显示器变化处理；
- 安全策略全部落地。

**验收**：
- 单屏启动 < 2s 显示首帧；
- 全屏游戏遮挡后 1s 内暂停，退出全屏 1s 内恢复；
- Explorer 重启后 5s 内自动恢复；
- 停止后无残留进程与窗口。

### P3 Session 与资源（约 0.5–1 天）

- 接入 `WallpaperSession` 的 Start/Stop/Pause/Resume/Restore；
- 全屏遮挡、平衡模式、资源监控、诊断报告；
- 多显示器独立启停。

**验收**：与视频壁纸行为一致；暂停期间 CPU 明显下降（记录实测值）；资源面板能看到 WebView2 进程。

### P4 UI 与导入入口（约 0.5–1 天）

- `ui/pages.js` 类型/筛选/标签；
- 导入按钮与拖入目录；
- 删除、应用、停止等现有动作对 Web 生效。

**验收**：从 UI 完成"导入目录 → 应用 → 切换 → 删除"全流程；详情页类型显示正确。

### P5 硬化与回归（约 1–2 天）

- 安全项逐条核对；
- 手动矩阵：1080p/4K、100%/150% 缩放、1/2/3 屏、锁屏/睡眠/唤醒、Explorer 重启、Sillune 退出；
- 5 分钟稳定性与帧率记录；
- 补集成测试与夹具页面。

**验收**：全部矩阵通过；无崩溃、无孤儿进程、无控制台报错。

## 6. 关键坑（提前规避）

1. **不要在 WorkerW 上直接放顶层窗口**：沿用 mpv 的宿主窗口 + `SetParent` 模式。
2. **WebView2 渲染进程不是子进程**：`Stop` 时要显式 `Close()` Controller 并销毁宿主窗口，否则会残留。
3. **file:// 的 CORS**：见 4.6，不要用虚拟主机映射。
4. **自动播放**：不要为了让 BGM 自动响而放宽策略；默认静音。
5. **多显示器**：每个 Controller 独立 URL 可能重复加载资源；共享 Environment，必要时同一页面用 `?display=` 区分。
6. **性能**：Canvas 全屏 60fps 很吃 GPU；平衡模式要通过暂停而非降分辨率实现，避免画面劣化。
7. **许可**：任何测试都不得把 HALOFLUX 文件放进仓库；手动验证放在仓库外的临时目录。

## 7. 非目标（本次不做）

- 不实现 Wallpaper Engine `project.json` 兼容；
- 不实现 `wp.js` / `wallpaperPropertyListener` 设置桥；
- 不把 Web 壁纸加入官方 CDN 目录；
- 不做在线 URL 壁纸（仅本地 file://）；
- 不做 MCP、不做 Magpie 事件总线、不读取 `usage.jsonl`；
- 不修改视频/图片壁纸的现有行为。

## 8. 风险与回退

| 风险 | 影响 | 回退 |
|---|---|---|
| WebView2 桌面层挂载在某些 Windows 版本不稳定 | 画面被图标盖住或抢焦点 | 保留开关，失败时回退到独立边框窗口并提示；默认功能关闭 |
| 全屏检测对无边框游戏失效 | 游戏时仍占 GPU | 现有 `WallpaperDisplayCovered` + 运行时切到平衡模式；记录已知限制 |
| 多屏 + 高 DPI 内存上涨 | 低配机卡顿 | 限制最大同时运行的 Web 壁纸数（如 2 屏），超出提示 |
| 第三方页面恶意行为 | 安全风险 | 4.5 的安全策略为硬性要求，不满足不合并 |

## 9. 交付要求

1. 先给实施计划与文件清单，确认后再改代码；
2. 每个阶段结束给出：改动文件、关键 diff、验证命令与结果；
3. 不提交、不推送；工作区保持可回退；
4. 测试结果如实报告，失败的用例不要标记为通过；
5. 最终输出按四段组织：方案简述 / 代码 / 验证点 / 可选优化。
