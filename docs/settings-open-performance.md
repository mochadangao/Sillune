# 「打开设置」响应慢与内存占用：改动说明、遗留问题与后续计划

| 项 | 内容 |
|---|---|
| 记录日期 | 2026-12-03 |
| 基于提交 | `eefef12`（Sillune 1.1.5） |
| 代码状态 | 实现已提交为 `682b644`；本文档为随附的根因、验证与后续计划说明 |
| 构建状态 | `windows-release` 全量构建通过，无编译警告 |
| 测量环境 | Windows 11 开发机，2560×1440、100% 缩放，WebView2 Runtime 155.0.4283.62，系统代理开启 |

本文面向接手继续开发的人：先讲问题的实测根因，再讲已经改了什么、怎么验证的、还剩什么问题，最后是后续步骤。
文中的行号以本次工作区为准，后续改动后请以函数名为准。

---

## 1. 问题与根因

### 1.1 现象

在收纳盒右键菜单里点「打开设置」，要等 1–7 秒才出现窗口，期间屏幕上没有任何反馈。所有组件的「打开设置」都走同一条路径，收纳盒只是入口之一。

### 1.2 链路

菜单命令本身是即时的。慢在它最终调用的 `Open(ManagerPage::X)`：设置管理窗口（`WebViewPageWindow`，一个 WebView2 页面）每次关闭都会被销毁，再打开要从零重建，并且在页面就绪前窗口刻意保持隐藏。

### 1.3 改动前的实测数据

来源：已安装版的 `%LOCALAPPDATA%\Sillune\Diagnostics\sillune.log`，当天 46 次打开记录。

| 阶段 | 中位数 | 异常情况 |
|---|---|---|
| UI 文件完整性校验（706 个文件逐个 SHA-256） | 0.27 s | 冷盘时 1.6–5.8 s（测试程序里见过 10.8 s） |
| 拉起 WebView2 浏览器进程 | 0.41 s | 关闭后几秒内重开时 4.2–4.8 s |
| 页面导航 | 2.17 s | 27/46 次卡在约 2.2 s，其余约 0.3 s |
| 页面脚本到就绪 | 0.13 s | 无 |
| **合计** | **2.9 s** | 最快 1.0 s，最慢 6.7 s |

### 1.4 三个根因

1. **`.local` 虚拟主机名导致每次导航卡约 2 秒**。页面用 `SetVirtualHostNameToFolderMapping` 映射 `sillune.local` 等主机名；WebView2 自己解析域名时（系统代理关闭的机器）会先对 `.local` 做一次约 2 秒才超时的解析。WebView2 官方文档对此有提示。本机因为开着系统代理，只在部分时段复现。
2. **完整性校验串行挡在浏览器启动之前**。校验完成前连 `WebView2Loader.dll` 都不加载。
3. **每次关闭都彻底销毁、页面就绪前不显示任何东西**。前者让每次打开都付全额成本，后者让等待期间零反馈。

### 1.5 内存实测（私有内存）

| 进程 | 设置窗口关闭 | 设置窗口打开 |
|---|---|---|
| `SilluneShell.exe` | 239 MB | 239 MB |
| `SilluneTaskbarCore.exe` | 60 MB | 60 MB |
| WebView2（6 个进程） | 0 | 413 MB（GPU 进程 274、渲染进程 77、浏览器进程 39、其余 23） |

结论：WebView2 只在设置窗口打开期间占内存，关闭后归零；**常驻的约 300 MB 在原生进程里**，与 UI 技术无关。所以没有选择“把 WebView 整体换成原生”，而是走混合路线：修冷启动路径 + 组件设置改原生面板 + 常驻内存单独治理。

---

## 2. 本次改动

### 2.1 阶段一：设置窗口冷启动

#### A. 虚拟主机改名 `.local` → `.localhost`

- 四个主机名：`sillune.localhost`（设置页、便签页、媒体服务的 CORS 来源）、`sillune-wallpaper.localhost`、`sillune-music.localhost`、`sillune-fonts.localhost`。
- 机械替换，涉及原生代码、页面代码、`ui/index.html` 的 CSP、`ui/SOURCES.md` 和 39 个测试文件。
- 有意保留：`ui/tests/music-online.test.js` 里的 `lume-music-artwork.local` 是“必须被拒绝的不可信主机”测试数据。
- 效果（同一测试程序，强制 WebView2 不走代理）：导航阶段 2234 ms → 约 230–300 ms。

#### B. 完整性校验移出关键路径

位置：`native-rebuild/platform/windows/webview_page_window.cpp`、`ui_integrity.cpp/.h`。

- **并行**：`Initialize()` 同时启动校验线程和 `StartBrowser()`。浏览器控制器先到时暂存在 `pendingController`，`AttachWhenReady()` 等两者都完成才调用 `AttachController()`。虚拟主机映射在 `AttachController()` 里才建立，所以**校验通过前页面的任何内容都不会被加载**，安全语义不变。
- **未变更即复用**：新增 `StampUiDirectory()`，只读取每个清单文件的大小和修改时间（不打开文件）。`VerifyUiTree()` 把这组“文件戳”与本进程上次完整校验通过时的记录比较，全等就跳过哈希。文件戳在哈希之前读取，哈希期间被替换的文件下次仍会被发现。缺文件、重解析点一律走完整校验。
- **预热**：`WebViewPageWindow::PrewarmUiCheck()`，托盘启动（`startHidden`）且非验证模式时调用，让第一次打开时已经没有哈希要做。
- 效果：同进程第二次打开，`ui-verified` 从 750 ms 降到 125–203 ms，并且不再挡在浏览器启动前面。

**注意：启动日志的阶段顺序变了。** `environment-ready`、`controller-ready` 现在可能早于 `ui-verified`，`controller-ready` 的含义从“已挂接”变成“控制器已创建”。解析日志时，导航耗时应按 `navigation-complete − max(controller-ready, ui-verified)` 计算。

启动超时（15 秒）的计时范围也相应调整：浏览器启动时开始计；控制器就绪而校验未完成时暂停；`AttachWhenReady()` 重新开始计。冷盘上的长时间校验不计入超时，与改动前一致。

#### C. 加载面：点击后立即有反馈

- `WebViewPageWindow::EnableLoadingSurface(lightTheme, english)`，默认关闭，外壳在非验证模式下开启。
- 实现是文件内的 `LoadingSurface` 类：一个无属主的 `WS_EX_TOOLWINDOW` 弹出窗口，位置和圆角与管理窗口完全一致，底色取自页面的 `--sillune-page-background`（深色 `#121212`、浅色 `#f5f5f7`），居中显示“Sillune 正在打开…”/“Opening Sillune…”。
- 管理窗口在 `Ready` 时 `ShowWindow` 之后才关闭加载面，桌面不会透出来；启动失败时加载面关闭，由管理窗口自己显示错误（原逻辑）。
- 管理窗口本身仍然“就绪前隐藏”，现有的首帧正确性测试不受影响。
- 效果：打开后约 0.17–0.19 秒加载面上屏。

#### D. 关闭后保留 1 分钟

- `WebViewPageWindow::ConfigureLinger(handler, milliseconds)`，0 表示关闭即销毁（默认）。外壳传 `ManagerLingerMilliseconds`（60000，`desktop_application.cpp:91`），验证模式传 0。
- 用户关闭（标题栏关闭按钮、Alt+F4、页面内关闭）时，`WM_CLOSE` 走 `CanLinger()` → `Linger()`：隐藏窗口，经已有的 `WebViewLifecycle` 走“隐藏 → 页面清理 → `TrySuspend` → 收缩工作集”，并启动计时器。到时才 `DestroyWindow`，之后流程与原来的关闭完全相同。
- 保留期内 `Present()` 调 `EndLinger()`，恢复并显示同一个窗口，页面不重新加载。
- 外壳主动关闭走 `RequestClose()`，它置 `hostClosing`，**始终真正销毁**（退出应用、`CloseManager()`）。
- 窗口被禁用时（有原生模态编辑器开着）不保留，直接销毁。
- 外壳新增 `ManagerShown()`（`visible && !Lingering()`），用于三处“管理窗口是否在用户面前”的判断：Dock 上 Sillune 图标的运行状态、更新提示是否就地展示、诊断问题是否改用通知。`visible` 本身在保留期内仍为 `true`，因为 `Run()` 还没返回。
- 保留回调里外壳会取消日历原生编辑器并刷新 Dock。

#### E. 没有做和撤回的

| 事项 | 结论 | 依据 |
|---|---|---|
| “先导航、后补状态” | 没做 | `tests/unit/desktop_application_test.cpp` 明确断言 “Ready sends both states before navigation”，是有意约定。要做需先改这条断言 |
| 等上一个浏览器进程退出再启动新的 | 试过，已完全撤回 | 销毁后立刻重开偶发约 6 秒。加了“等旧进程退出（上限 3 秒）”的门后 6 次里仍有 1 次慢，不加是 8 次里 2 次，无法证实收益。慢的那次里旧进程已退出，时间花在 `CreateCoreWebView2Controller` 内部（约 3.8 秒），原因未明 |
| 跳过首页远程封面的 800 ms 等待 | 没做 | 实测页面脚本阶段最长 0.22 秒，不是瓶颈 |

### 2.2 阶段二：原生设置面板

#### 结构

```
core/settings_panel/settings_panel.{h,cpp}          面板模型，与平台无关
  Content / Row(Section|Toggle|Slider|Choice|Button)
  Arrange() 布局   HitTest() 命中   SliderValueAt() 取值   NextFocus() 焦点顺序

platform/windows/settings_panel/settings_panel_window.{h,cpp}   面板窗口
  SettingsPanelWindow::Show / Update / Close / IsOpen / Handle
  只负责绘制和输入；用 WidgetCanvas + LayeredSurface 绘制，不起任何进程

apps/shell/organizer_settings_panel.{h,cpp}          收纳盒的映射
  OrganizerSettingsContent(organizer-state JSON, english) -> Content
  OrganizerSettingsCommand(rowId, value)               -> ui::PageCommand

apps/shell/desktop_application.cpp                    接线
  ShowOrganizerSettings / ApplyOrganizerSetting / RefreshOrganizerSettings
```

#### 数据流

1. 收纳盒菜单「打开设置」→ `organizer_session.cpp` 里先 `Select(该窗口)` 再调 `openSettings` 回调 → `ShowOrganizerSettings()`。
2. 外壳用 `organizer.State()`（与网页收到的 `organizer-state` 是同一条消息）生成面板内容，在鼠标位置旁打开面板。
3. 用户操作一行 → `ApplyOrganizerSetting(rowId, value)` → `OrganizerSettingsCommand()` 得到页面命令 → `Dispatch(command, false, organizer.SelectedHandle())`。这与菜单里选材质走的是同一条路，包括材质权限流程。
4. `Dispatch` 的收纳盒分支处理完后调 `RefreshOrganizerSettings()`，面板显示最新状态。收纳盒自己的通知回调也会调它，所以从菜单或网页改了设置，开着的面板同样跟着变。

关键点：**面板发的是和网页完全相同的页面命令**，`OrganizerSession` 的业务逻辑一行没动（只加了一个只读的 `SelectedHandle()`）。单元测试直接断言“每一行的命令 == `ParsePageCommand(网页发的字符串)`”。

#### 面板行为

- 尺寸 340 DIP 宽，高度随行数；打开位置在鼠标右下 12 DIP，限制在当前显示器工作区内（留 8 DIP 边距）。
- 标题栏区域可拖动，× 或 Esc 关闭。不会因为点击别处而自动关闭，也不置顶。
- 滑块拖动时只预览，松手才提交（与网页的 `change` 事件一致）；拖动被打断（别的窗口抢走鼠标）则恢复原值、不提交。
- 键盘：Tab / Shift+Tab 移动焦点，方向键调整滑块和选项（每步提交一次），Home / End 到滑块两端，空格 / 回车操作开关和按钮。
- 强调色取系统 DWM 强调色；语言随应用语言设置。
- 已注册到窗口层级策略（`window_layer::Kind::Editor`，策略属主是对应的收纳盒窗口）：全屏应用保护等规则对它生效。
- 应用退出、最后一个收纳盒窗口关闭时面板自动关闭。面板创建失败时退回打开管理窗口。
- 有多个收纳盒窗口时，标题显示“图标收纳 · 组件 N”。

#### 面板里有什么

材质（液态玻璃 / 磨砂玻璃）、图标大小（50–120%）、图标间距（0–24 px）、图标名称、自动收纳新图标、恢复默认设置、“玻璃参数与更多设置…”。

最后一项打开管理窗口的收纳盒设置页：27 个玻璃参数（带小数、分 5 组）和功能说明仍然只在网页里。

#### 实测

打开约 67 ms，私有内存增加约 5.8 MB，不加载 `WebView2Loader.dll`。对比管理窗口：约 1 秒、413 MB。

### 2.3 文件清单

**新增**

| 路径 | 行数 | 说明 |
|---|---|---|
| `native-rebuild/core/settings_panel/settings_panel.{h,cpp}` | 93 + 164 | 面板模型 |
| `native-rebuild/platform/windows/settings_panel/settings_panel_window.{h,cpp}` | 42 + 526 | 面板窗口 |
| `native-rebuild/apps/shell/organizer_settings_panel.{h,cpp}` | 25 + 136 | 收纳盒映射 |
| `native-rebuild/tests/unit/settings_panel_model_test.cpp` | 138 | 布局、命中、滑块、焦点 |
| `native-rebuild/tests/unit/organizer_settings_panel_test.cpp` | 88 | 内容与命令映射 |
| `native-rebuild/tests/unit/settings_panel_window_test.cpp` | 293 | 真实窗口：指针、拖动、键盘、关闭 |
| `native-rebuild/tests/unit/desktop_organizer_settings_test.cpp` | 188 | 完整应用里的端到端 |
| `native-rebuild/tests/unit/webview_linger_test.cpp` | 99 | 关闭保留 |
| `native-rebuild/tests/unit/webview_loading_surface_test.cpp` | 142 | 加载面 |

**修改（有逻辑变化的）**

| 路径 | 变化 |
|---|---|
| `platform/windows/webview_page_window.{cpp,h}` | 并行启动、文件戳复用、加载面、关闭保留、主机名（+262 / −23） |
| `platform/windows/ui_integrity.{cpp,h}` | `UiFileStamp`、`StampUiDirectory()` |
| `apps/shell/desktop_application.cpp` | 面板接线、`ManagerShown()`、保留配置、预热 |
| `apps/shell/organizer_session.{cpp,h}` | 新增 `SelectedHandle()` |
| `cmake/LayerCore.cmake`、`LayerPlatform.cmake`、`LayerSessions.cmake` | 新源文件、`sillune-settings-panel`、`sillune-organizer-settings-panel` 两个库 |
| `tests/unit/CMakeLists.txt` | 6 个新测试目标 |
| `tests/unit/ui_integrity_test.cpp` | 文件戳的断言 |

**修改（仅主机名替换）**：`apps/shell/` 3 个（`music_background_session.cpp`、`music_library_worker.cpp`、`wallpaper_session.cpp`）、`core/music/music_background.cpp`、`platform/windows/notes/notes_page_window.cpp`、`platform/windows/wallpaper/media_server.{cpp,h}`、`ui/` 下 8 个文件（7 个页面文件和 `SOURCES.md`）、`tests/unit/` 6 个、`ui/tests/` 33 个。

**新增的 CMake 测试目标**：`sillune-settings-panel-model-test`、`sillune-organizer-settings-panel-test`、`sillune-settings-panel-window-test`、`sillune-desktop-organizer-settings-test`、`sillune-webview-linger-test`、`sillune-webview-loading-surface-test`。它们还没有加进根 `CMakeLists.txt` 的 `sillune_acceptance_probe_targets`（打包验收清单），是否加入待定。

---

## 3. 验证情况

### 3.1 已通过

| 验证 | 结果 |
|---|---|
| 6 个新增测试 + 扩充的 `sillune-ui-integrity-test` | 全部通过 |
| `sillune-webview-page-window-test`（首帧、圆角、关闭） | 通过 |
| `sillune-desktop-organizer-test`（网页设置页的端到端） | 通过 |
| 页面测试 `node --test tests/*.test.js` | 920 个：637 通过、0 失败、283 跳过，与改动前一致 |
| 相关原生测试 76 个 | 66 通过、10 失败，10 个均非本次引入（见 3.2） |

端到端测试 `sillune-desktop-organizer-settings-test` 在完整应用里断言：向收纳盒窗口发「打开设置」命令后，出现的是 `SilluneSettingsPanel` 窗口、没有管理窗口、`WebView2Loader.dll` 未加载；在面板里改开关、材质、滑块后，三项都写进了收纳盒配置文件。

### 3.2 当前失败的 10 个测试（都不是本次引入）

| 测试 | 失败信息 | 判定依据 |
|---|---|---|
| `sillune-organizer-session-test` | “material save failure rolls back runtime” 之后崩溃 `0xc0000409` | 改动前的二进制同样失败 |
| `sillune-desktop-application-test` | “desktop scenario deadline” | 改动前的二进制同样失败 |
| `sillune-webview-application-commands-test` | “trusted bounded application messages were not deferred exactly once” | 改动前的二进制同样失败 |
| `sillune-organizer-icon-host-test` | “folder shortcut is resolved to its directory before Shell execution” | 用未改动的 `HEAD` 单独编译后同样失败 |
| `sillune-organizer-large-collection-test` | “every intersecting visible item is requested” | 用未改动的 `HEAD` 单独编译后同样失败 |
| `sillune-wallpaper-session-test` | `import-limit` 偶发失败或超时 | 不稳定：未改动的二进制并排跑 4 轮，2 败 1 超时 |
| `sillune-webview-island-release-test` | 期望 5 个组件、5 个标签 | 页面实际上报 6 个组件、多一个 `tools` 标签，测试预期落后于产品 |
| `sillune-desktop-music-account-test` | “all three provider accounts stay present” 等 | 首个失败断言针对未改动的原生账号状态；**未用 `HEAD` 复验** |
| `sillune-desktop-minimize-test` | “animation WebView integration deadline” | 该功能当前隐藏（`minimizeVisible=false`），`CMakeLists.txt` 注释已说明它不在验收清单里 |
| `sillune-private-messages-test` | 私有消息登记表与源码不一致 | 报出的文件（控制中心、Dock、待办表单）本次都没碰，本次也没新增 `WM_APP` 消息 |

这些失败让回归结果很吵，建议单独清理（见 5.4）。

### 3.3 没有验证的

- **已安装版没有替换、没有重启**。加载面、1 分钟保留、托盘预热在真实使用里的表现只由测试程序覆盖。
- 全量 294 个原生测试没跑，只跑了相关的 76 个。
- 283 个需要 Playwright 的页面测试被跳过（需要 `SILLUNE_UI_BROWSER_TESTS=1`、`SILLUNE_PLAYWRIGHT_DIR` 等环境变量）。
- 面板只在 100% 缩放、深色下看过截图。其他 DPI、多显示器、浅色主题未测。
- 打包流程（`tests/scripts/package-original-pages.ps1`、Inno Setup）没跑。
- 便签页窗口（`notes_page_window.cpp`）只改了主机名；便签功能当前隐藏，这条路径没有被执行到。
- `.localhost` 的效果只在 WebView2 Runtime 155 上测过。

---

## 4. 遗留问题与风险

按“需要有人拿主意或动手”的紧迫程度排序。

### 4.1 需要在提交前确认的

1. **页面本地存储会清空一次。** 页面来源从 `https://lume.localhost` 变成 `https://sillune.localhost`，旧来源下的 localStorage 不会带过来。涉及的键：`sillune.home.hero`（首页封面缓存）、`sillune-diagnostics-v1` 及相关键（诊断历史）、`sillune.notes.*`（便签页界面偏好）、在线音乐歌单缓存。都是缓存或界面偏好，用户数据（便签内容、组件配置、歌曲库）在原生侧文件里，不受影响。没有做迁移；如果认为诊断历史不能丢，需要在页面首次加载时从原生侧回灌。
2. **保留期内的语义是“最小化”而不是“关闭”。** 原来关闭后立即执行的收尾（`MusicAction::Close`、壁纸 `EndPreview`、账号 `EndStats`）现在推迟到 1 分钟后真正销毁时。保留期内走的是和最小化相同的“页面不可见”路径（取消音乐账号/在线/字体/背景任务、通知页面暂停）。**没有手动验证**以下场景：正在播放音乐时关闭、壁纸预览中关闭、统计计时中关闭。如果任何一个不对，最简单的处理是在保留回调（`ConfigureLinger` 的 handler，`desktop_application.cpp:699`）里补上对应的收尾调用。
3. **保留期内重开停在上次的页面。** 从托盘打开走 `Open(ManagerPage::Home)`，而 `Navigate()` 对 `Home` 不发消息，所以看到的是关闭前的页面。如果希望“从托盘打开总是回首页”，在 `Present()` 结束保留后补发一条回首页的导航即可。
4. **完整性校验的防篡改语义略有放宽。** 同一进程生命周期内，一个文件被改写但大小和修改时间都保持不变时，不会被再次发现（重启进程后会）。如果不能接受，删掉 `VerifyUiTree()` 里的文件戳比较即可回到每次全量哈希，并行启动的收益不受影响。

### 4.2 已知但未解决的

5. **真正销毁后立刻重开，偶发约 6 秒。** 测试里约 1/6 到 1/4 的概率，时间花在 `CreateCoreWebView2Controller` 内部，原因未明（见 2.1 E）。1 分钟保留期内重开不受影响，所以用户只会在“关闭超过 1 分钟后、WebView2 进程刚退出的几秒内”再打开时遇到。
6. **保留期内 WebView2 内存不释放。** 已挂起并收缩工作集，但进程都在；挂起态的实际占用没有测。时长是 `ManagerLingerMilliseconds`。
7. **面板的局限：**
   - 仅深色外观，不跟随应用的浅色主题。
   - 没有读屏支持（没有实现 UI Automation）。
   - 标签文字过长时会被裁掉，没有省略号。
   - 行数超过屏幕高度时没有滚动（现在只有 9 行，不会触发）。
   - 打开位置取鼠标位置；用键盘菜单键触发时位置可能不理想。
   - 只接了收纳盒；其余组件的「打开设置」仍打开管理窗口。
   - 收纳盒设置现在有网页和原生两处实现，改设置项时两处都要改。
   - **2026-12-08 更新：** 上述两条已不成立。所有桌面组件的「打开设置」都改走同一个原生面板（`apps/shell/widget_settings_panel.*`），按各自状态消息生成行；「更多设置…」仍进入管理窗口。收纳盒原有的行与命令映射被原样复用。
8. **加载面的局限：** 固定文字、无动画；是工具窗口，加载期间任务栏没有按钮（管理窗口出现后才有）；不能拖动。
9. **常驻内存没有动。** `SilluneShell.exe` 的 239 MB 和 `SilluneTaskbarCore.exe` 的 60 MB 是阶段三的内容。
10. **管理窗口打开时的 413 MB 没有动。** 其中 GPU 进程 274 MB。

### 4.3 环境与工具上的坑

- 构建前必须 `chcp 65001`，否则 Ninja 解析不了中文的 `/showIncludes` 前缀，头文件依赖会丢失（`BUILDING.md` 已说明）。
- `BUILDING.md` 写的 `node --test tests/` 在 Node 22 上会报 `MODULE_NOT_FOUND`，要用 `node --test tests/*.test.js`（官方构建用的是 Node 24）。
- `SettingsPanelWindow` 所在线程必须是 COM 单元（`WidgetCanvas` 需要）。外壳的 UI 线程满足；新写测试时要自己 `CoInitializeEx`。
- 验证模式（`options.verification=true`）下不显示加载面、不保留，因为现有探针假定“就绪前本线程没有可见窗口”“关闭即结束 `Run()`”。

---

## 5. 后续计划

### 5.1 收尾（提交前）

1. **手动验证**（需要先退出已安装版，再运行 `build-artifacts/native-rebuild/release/SilluneShell.exe`）：
   - 收纳盒右键「打开设置」：面板立即出现；任务管理器里没有 `msedgewebview2.exe`；拖动滑块松手后生效；Esc 和 × 都能关闭；“玻璃参数与更多设置…”能打开管理窗口并停在收纳盒设置页。
   - 托盘打开管理窗口：先出现“Sillune 正在打开…”，再出现页面，无闪烁。
   - 关闭后 1 分钟内重开：瞬间出现；1 分钟后 `msedgewebview2.exe` 全部消失。
   - 4.1 第 2 条列的三个场景。
   - 关闭系统代理后打开一次，日志里 `navigation-complete − max(controller-ready, ui-verified)` 应在 0.3 秒左右。
   - 浅色主题、125% / 150% 缩放、双显示器各看一眼面板和加载面。
2. **对 4.1 的四条拿主意**，按结论调整代码。
3. **提交拆分建议**（需要对 `webview_page_window.cpp` 和 `desktop_application.cpp` 做分块暂存）：
   1. 主机改名（纯机械替换，约 55 个文件）。
   2. 完整性校验并行、文件戳、预热。
   3. 加载面。
   4. 关闭保留。
   5. 设置面板框架 + 收纳盒接入 + 测试。

   最少也应把第 1 项单独成一个提交，它文件多但没有逻辑。

### 5.2 阶段二续：把面板推到其余组件

#### 先补面板能力

迁移其他组件之前，面板需要先支持这些（按需要它的组件数量排序）：

| 能力 | 谁需要 | 做法建议 |
|---|---|---|
| 浅色外观 | 全部 | 配色常量改为按主题取值，`Show()` 增加主题参数 |
| 颜色行 | 时钟、日历、性能、番茄钟、倒数日、频谱、今日待办 | 新增 `RowKind::Color`，点击后调已有的 `SilluneWidgetColorPicker::Show(owner, color, default)` |
| 下拉/列表选择 | 时钟样式、日历样式、天气城市（9 项）、倒数日预设（8 项） | 超过 3 项的 `Choice` 改为点击弹出列表，可复用 `SilluneWidgetMenu::ShowItems` |
| 滚动 | 番茄钟、Dock 等行数多的 | 内容高度超过工作区时启用滚轮滚动 |
| 文字省略 | 英文界面 | 参考 `control_center_window.cpp` 里 `Text()` 的二分截断 |
| 读屏支持 | 全部 | 实现 UI Automation provider；工作量最大，可最后做 |

#### 接入一个组件的步骤

以收纳盒为样板，每个组件是同样的四步：

1. 新增 `apps/shell/<组件>_settings_panel.{h,cpp}`，提供两个纯函数：状态消息 → `Content`，`(rowId, value)` → `ui::PageCommand`。
2. 新增单元测试，断言每一行的命令等于 `ParsePageCommand(L"v1|<组件>|…")`，样板是 `organizer_settings_panel_test.cpp`。
3. 在 `desktop_application.cpp` 里把该组件的 `open` 回调从 `Open(ManagerPage::X)` 改成打开面板，并在 `Dispatch` 的对应分支和该组件的通知回调里刷新面板。
4. 新增端到端测试，样板是 `desktop_organizer_settings_test.cpp`。

现在外壳里只有一个 `settingsPanel` 成员和三个收纳盒专用函数。接第二个组件时，建议把“内容函数、命令函数、策略属主窗口”收成一个小结构，改成通用的 `ShowWidgetSettings()`，而不是每个组件复制三个函数。

多实例组件（`WidgetInstances<T>`）的回调形如 `X.Show(file); Open(ManagerPage::X);`：`Show(file)` 已经把“设置页显示哪个实例”切到被点击的那个，之后 `X.State()` 就是该实例的状态，面板直接用即可。

#### 各组件的接线位置与规模

“页面命令数”来自 `core/ui/page_bridge.cpp`（精确命令 / 区间命令）。“主要控件”是按 `PageCommand` 枚举推断的，迁移前请对照对应的网页设置页核对。

| 组件 | 接线行（`desktop_application.cpp`） | 网页设置页 | 页面命令数 | 主要控件 | 建议顺序 |
|---|---|---|---|---|---|
| 黄历 | 461 | `ui/almanac.js` | 5 / 1 | 材质、重置 | 1 |
| 今日待办 | 420 | `ui/today-todo.js` | 7 / 0 | 材质（三选）、颜色 | 2 |
| 性能 | 426（灵动岛入口 364） | `ui/performance.js` | 10 / 1 | 样式（3）、材质、颜色 | 3 |
| 天气 | 468（灵动岛入口 363） | `ui/weather.js` | 20 / 1 | 样式（4）、城市（9）、材质、刷新 | 4 |
| 频谱 | 454 | `ui/spectrum.js` | 7 / 8 | 样式（3）、大小与条宽滑块、颜色 | 5 |
| 日历 | 412 | `ui/calendar.js` | 17 / 1 | 样式（多）、材质、三个颜色 | 6 |
| 番茄钟 | 432 | `ui/pomodoro.js` | 13 / 6 | 样式、四个时长滑块、开关、颜色 | 7 |
| 时钟 | 393 | `ui/clock.js` | 20 / 2 | 样式（10）、材质、缩放、颜色、位置编辑 | 8 |
| 倒数日 | 438 | `ui/countdown.js` | 13 / 3 | 样式、预设、日期、颜色 | 9 |
| 时光 | 447 | `ui/moments.js` | 9 / 4 | 样式、间隔、添加/清空文件 | 10 |
| Dock | 483 | `ui/dock.js` | 37 / 12 | 很多 | 留在网页 |
| 灵动岛 | 331、335 | `ui/dynamic-island.js` | — | 很多 | 留在网页 |
| 桌面音乐 | 522、817 | `ui/music.js` | — | 未评估 | 待评估 |
| 轮盘 | 477 | `ui/radial.js` | 7 / 1 | 快捷键捕获 | 留在网页（功能当前隐藏） |

桌面图标、任务栏、最小化动画没有桌面上的「打开设置」入口，不需要面板。

每个组件的玻璃参数（27 个带小数的滑块）建议继续留在网页里，面板用“更多设置…”跳转。

全部迁完后，管理窗口里对应的“设置”标签页可以考虑只保留玻璃参数和功能说明，消除两处实现。

### 5.3 阶段三：常驻内存归因

目标是先知道 239 MB 花在哪，再决定砍什么。目前只有线索，各占多少没有测。

**第一步（不需要专门工具）：逐个关功能采样。** 依次关掉收纳盒、Dock、灵动岛、壁纸、各组件，每次用附录 C 的命令采样 `SilluneShell.exe` 的私有内存，得到一张“功能 → 内存”的表。这一步半天能做完，能直接指出最大的几项。

**第二步：用 VMMap 看内存类型。** 按 Image、Heap、Private Data、Stack 分类，定位是模块映像、堆还是显存映射。

**已有线索（按可疑程度）：**

| 线索 | 证据 | 可能的处理 |
|---|---|---|
| 进程内多个 D3D 设备 | NVIDIA 驱动模块 `nvwgf2umx.dll`（83 MB 映像）、`nvgpucomp64.dll`（56 MB）被加载；创建点分布在 `material_engine.cpp`（3 处）、`d3d11_glass_backend.cpp`、`dock_genie_renderer.cpp`（3 处）、`island_preview.cpp`（2 处）、`glass-capture.h`、`self_check.cpp`（2 处） | 共享一个设备；无玻璃可见时释放 |
| 软件渲染器被加载 | `D3D10Warp.dll` 在进程内 | 查是谁创建了 WARP 设备（自检？预览？），用完即释放 |
| 运行时着色器编译器 | `d3dcompiler_47.dll` 在进程内，而构建已生成 `material-shader-bytecode.h` | 确认是否还有运行时编译，改用预编译字节码 |
| 第三方外壳扩展进了进程 | `TortoiseGit.dll`、`libsvn_tsvn.dll`、`FileSyncShell64.dll`（OneDrive）等 | 来自收纳盒的资源管理器右键菜单和图标提取；图标已有 `SilluneIconHost.exe` 进程外方案，右键菜单可以照此移出 |
| 线程数 | 93 个线程 | 梳理常驻工作线程，按需启动 |
| 位图与缓存 | `WidgetCanvas` 软件位图、收纳盒图标缓存、壁纸目录、诊断状态 | 第一步的表会显示它们是否值得处理 |

`SilluneTaskbarCore.exe` 的 60 MB 是独立进程，单独评估。

### 5.4 其他可做的优化

| 事项 | 说明 |
|---|---|
| 清理 3.2 的失败测试 | 更新落后于产品的断言（灵动岛、音乐账号）、修私有消息登记表、给 `import-limit` 的 10 秒期限留余量、查三个改动前就失败的测试 |
| 降低管理窗口打开时的内存 | GPU 进程 274 MB 是最大头。可评估：非音乐页时调用 `put_MemoryUsageTargetLevel(LOW)`；浏览器启动参数。音乐可视化用到 WebGL，动 GPU 相关参数要小心 |
| 缩短页面加载 | `app.js` 有 35 个静态 import、`index.html` 有 17 个样式表，全部首屏加载。可以打包合并，或按页面懒加载。现在导航约 0.3 秒 + 脚本约 0.15 秒 |
| 先导航后状态 | 见 2.1 E，需要先改 `desktop_application_test.cpp` 的断言 |
| 查清“销毁后立刻重开 6 秒” | 见 4.2 第 5 条。可以用 `ICoreWebView2Environment5::add_BrowserProcessExited` 和 ETW 看 `CreateCoreWebView2Controller` 在等什么 |
| 把新测试加入验收清单 | 根 `CMakeLists.txt` 的 `sillune_acceptance_probe_targets` |

---

## 附录

### A. 构建与测试命令

在 “x64 Native Tools Command Prompt for VS 2022” 里：

```bat
chcp 65001
cd native-rebuild
cmake --build --preset windows-release
```

只构建并运行本次相关的测试：

```bat
cmake --build --preset windows-release --target sillune-settings-panel-model-test sillune-organizer-settings-panel-test sillune-settings-panel-window-test sillune-desktop-organizer-settings-test sillune-webview-linger-test sillune-webview-loading-surface-test sillune-ui-integrity-test
cd ..\build-artifacts\native-rebuild\release
ctest -R "^sillune-(settings-panel|organizer-settings-panel|desktop-organizer-settings|webview-linger|webview-loading-surface|ui-integrity|webview-page-window|desktop-organizer)" --timeout 150
```

本次回归用的范围（76 个）：

```bat
ctest -R "^sillune-(webview|ui-integrity|interface-scale|desktop-|music-(background|library_worker|webview|font)|wallpaper|organizer|settings-panel|private-messages|window-layer|control-center|widget-menu)" --timeout 150
```

页面测试（在 `native-rebuild/ui/` 下）：

```bat
node --test tests/*.test.js
```

测试产物：面板截图在 `build-artifacts/native-rebuild/release/verification/settings-panel/panel.bmp`，加载面截图在 `…/verification/loading-surface/surface.bmp`。

### B. 测量打开耗时

验证模式的测试程序会把每个启动阶段打到标准输出，正式版写进 `%LOCALAPPDATA%\Sillune\Diagnostics\sillune.log`，格式都是：

```
webview-startup <阶段> elapsedMs=<从创建窗口起的毫秒数>
```

阶段依次可能出现：`integrity-check`、`environment-ready`、`controller-ready`、`ui-verified`（或 `ui-recovered`）、`navigation-complete`、`page-ready`。`page-ready` 的数值就是总耗时。

不动系统代理就能复现“域名解析卡顿”的方法：给测试程序设环境变量，让 WebView2 不走代理。

```bash
WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--no-proxy-server" ./sillune-desktop-organizer-test.exe
```

这个测试会连续打开两次管理窗口，第二次能看到“同进程再次打开”的数据。

### C. 测量内存

PowerShell，列出 Sillune 自己的进程和属于 Sillune 的 WebView2 进程：

```powershell
$all = Get-CimInstance Win32_Process
$all | Where-Object { $_.Name -like 'Sillune*' -or
    ($_.Name -eq 'msedgewebview2.exe' -and $_.CommandLine -like '*\Sillune\WebView2*') } |
  ForEach-Object {
    $kind = if ($_.CommandLine -match '--type=([a-z-]+)') { $Matches[1] } else { 'main' }
    $process = Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue
    '{0,-20} {1,-16} private={2,6:N0} MB' -f $_.Name, $kind, ($process.PrivateMemorySize64 / 1MB)
  }
```

管理窗口的窗口类名是 `SilluneOriginalPageWindow`，面板是 `SilluneSettingsPanel`，加载面是 `SilluneManagerLoadingSurface`。用 PowerShell 调 `FindWindowW` 时，标题参数要传 `[NullString]::Value`；传 `$null` 会被封送成空字符串，只能匹配到无标题窗口。

### D. 关键常量

| 常量 | 位置 | 值 | 含义 |
|---|---|---|---|
| `ManagerLingerMilliseconds` | `apps/shell/desktop_application.cpp` | 60000 | 关闭后保留时长 |
| `kStartupTimeoutMilliseconds` | `platform/windows/webview_page_window.cpp` | 15000 | 页面启动超时 |
| `kLoadingDarkBackground` / `kLoadingLightBackground` | 同上 | `#121212` / `#f5f5f7` | 加载面底色，须与 `app.css`、`theme.css` 的 `--sillune-page-background` 一致 |
| `kPageCornerRadiusCss` | 同上 | 34 | 页面圆角，须与 `app.css` 的 `#app` 一致 |
| `kPanelWidth` 等布局常量 | `core/settings_panel/settings_panel.cpp` | 340 DIP 等 | 面板布局 |
| `kMinimumIconScale` / `kMaximumIconScale` | `apps/shell/organizer_settings_panel.cpp` | 50 / 120 | 须与 `page_bridge.cpp` 里 `v1\|organizer\|iconScale\|` 的范围一致 |

### E. 参考资料

- WebView2 `SetVirtualHostNameToFolderMapping` 文档（关于 `.local` 的提示）：<https://learn.microsoft.com/en-us/microsoft-edge/webview2/reference/win32/icorewebview2_3>
- WebView2Feedback issue #2381（虚拟主机导航延迟约 2 秒）：<https://github.com/MicrosoftEdge/WebView2Feedback/issues/2381>
