# 构建说明

只支持在 Windows x64 上构建，产物是 x64 程序。以下版本是官方构建实际使用的版本；更新的版本通常也可以，
但不保证与官方安装包逐字节一致。

## 1. 环境

| 工具 | 官方构建版本 | 说明 |
|---|---|---|
| Windows | 10 / 11 x64 | |
| Visual Studio 2022 Build Tools | MSVC 14.44（cl 19.44.35227） | 安装“使用 C++ 的桌面开发”工作负载，包括 MSVC x64/x86 生成工具、Windows SDK、C++ CMake 工具 |
| Windows SDK | 10.0.26100.0 | 需包含 C++/WinRT 头文件（`cppwinrt/winrt/Windows.Graphics.Capture.h`），材质模块要用 |
| CMake | 3.25 或更高（官方用 4.3.2） | |
| Ninja | 1.13.2 | 或使用 Build Tools 自带的 Ninja |
| PowerShell | Windows PowerShell 5.1 或 PowerShell 7 | 构建材质 DLL、打包脚本 |
| Node.js | 24.x（官方用 24.15.0） | 只用于运行界面测试和重新生成音乐特效包（可选） |
| Inno Setup | 6.x | 只用于生成安装程序（可选） |
| innounp | 任意版本 | 打包脚本用它解开安装包做校验（可选） |
| 7-Zip（`7zr.exe`） | 26.04 | 生成按需运行库（音乐/壁纸播放器/任务栏框架）的 7z 下载包；打包脚本优先使用 `SILLUNE_7ZR`，否则按固定 SHA-256 下载官方 `7zr.exe` |

首次配置时 CMake 会从 nuget.org 下载固定版本的 WebView2 SDK（1.0.2903.40，校验 SHA-256），
需要能访问网络；下载后缓存在 `build-artifacts/dependencies/`。如果代理或防火墙导致下载失败
（例如报 `SSL peer certificate ... was not OK`），可以手动下载
`https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg`，
改名为 `sdk.zip` 放到 `build-artifacts/dependencies/webview2-1.0.2903.40/`，CMake 会校验它的 SHA-256。
客户端界面使用的第三方源码与资源随仓库提供。在线音乐运行库另有固定版本的 npm 依赖；生成包含该运行库的安装包时，还需要访问 npm、Node.js 下载站以及锁文件记录的上游地址。

## 2. 编译

在 “x64 Native Tools Command Prompt for VS 2022”（或先运行 `vcvars64.bat`）里，进入本仓库根目录：

```bat
chcp 65001
cd native-rebuild
cmake --preset windows-release
cmake --build --preset windows-release
```

`chcp 65001` 让 Ninja 正确识别中文系统下编译器的依赖输出，建议保留。

产物在 `build-artifacts/native-rebuild/release/`（与 `native-rebuild/` 同级）。主要文件：

- `SilluneShell.exe`：主程序；`SilluneLauncher.exe`：启动器
- `SilluneMusicHost.exe`、`SilluneIconHost.exe`、`SilluneMinimizeHost*.exe`：辅助进程
- `SilluneGlass.dll`：材质；`sillune-mpv-stream.dll`：mpv 插件
- `ui/`：界面网页资源；`taskbar-runtime/`：任务栏核心

直接运行 `SilluneShell.exe` 即可启动。壁纸播放还需要 mpv：把 `mpv.exe`（及其 `d3dcompiler_43.dll`）
放到 `build-artifacts/native-rebuild/wallpaper-runtime/`，或从已安装的 Sillune 目录的 `wallpaper-runtime/` 复制。

## 3. 测试

```bat
ctest --preset windows-release
```

界面测试（在 `native-rebuild/ui/` 下）：

```bat
node --test tests/
```

部分测试依赖桌面环境（真实窗口、显卡、Edge），在无桌面的环境中会失败或跳过。

## 4. 生成安装程序（可选）

在线音乐运行库的源码位于 `native-rebuild/music-runtime/`，Folia 适配器原始源码、修改记录和许可保存在其 `vendor/` 下。生成运行库需要官方 Node.js 24.15.0，在 `native-rebuild/` 下运行：

```powershell
.\tools\build-folia-runtime.ps1 -Destination ..\build-artifacts\music-runtime-stage -NodePath 'C:\Program Files\nodejs\node.exe'
```

目标目录须为空。构建脚本使用锁文件安装依赖，生成运行库清单并核对哈希。打包时可以通过 `-MusicRuntimeRoot <运行库目录>` 复用已验证的运行库。

下载包使用 7z（LZMA2）压缩，客户端用仓库内 `native-rebuild/vendor/7z/` 的 LZMA SDK 解码。打包脚本按以下顺序查找 `7zr.exe`：`package-folia-runtime.ps1 -SevenZipPath`、环境变量 `SILLUNE_7ZR`、`build-artifacts/tools/7z/7zr.exe`；最后一项缺失时会从 7-zip.org 下载并校验固定 SHA-256。

运行库下载地址跟随「壁纸仓库地址」设置：填写 `http://10.0.0.5:9099/sillune` 这样的仓库根时，客户端从 `<仓库根>/static/package/SilluneMusicRuntime-<sha256 前 16 位>.7z` 下载；留空则使用安装包内 `music-runtime.json` 记录的地址（默认官方 CDN）。打包时可用 `-MusicRuntimeBaseUrl` 指定描述文件里的默认地址，例如 `http://10.0.0.5:9099/sillune/static/package`。客户端只要求地址以归档文件名结尾，并在下载后校验归档哈希和逐文件清单；归档文件本身与服务器地址无关，换地址不需要重新压缩。

视频壁纸播放器（mpv）同样按需下载：`tools/package-wallpaper-runtime.ps1` 从 `build-artifacts/native-rebuild/wallpaper-runtime/` 与 release 目录的 `sillune-mpv-stream.dll` 生成 `SilluneWallpaperRuntime-<sha256 前 16 位>.7z` 和 `wallpaper-runtime.json`，安装包只携带描述文件；首次播放视频壁纸时客户端下载并校验归档。下载地址同样跟随「壁纸仓库地址」设置，打包时用 `-WallpaperRuntimeBaseUrl` 指定默认值，留空依次回退到 `-MusicRuntimeBaseUrl` 与官方 CDN。加 `-IncludeWallpaperValidationRuntime` 则把播放器直接打进安装包，仅用于验证，验收说明会标注 validation-only。

任务栏 WinUI 框架（`VCLibs.appx` 与 `Microsoft.UI.Xaml.2.8.appx`）也改为按需：打包脚本调用 `tools/package-taskbar-frameworks.ps1`，按目标架构从 `native-rebuild/vendor/taskbar-runtime/2026.1/<架构>/frameworks/` 生成 `SilluneTaskbarFrameworks-<sha256 前 16 位>.7z` 和 `taskbar-frameworks.json`，安装包只携带描述文件。客户端启动任务栏核心前先查询当前用户已注册的框架版本：已满足则不下载也不部署；否则下载归档、逐文件校验后从缓存目录暂存并部署。描述文件随架构不同（同一输出目录里后打包的架构会覆盖前一个描述文件），发布时每个架构各自上传自己的归档。

打包完成后可以自动把归档上传到服务器：`publish-folia-runtime.ps1` 从输出目录读取 `music-runtime.json`、`wallpaper-runtime.json`（存在时）与 `taskbar-frameworks.json`（存在时），找到对应归档，校验本地大小与 SHA-256 后复制到 `-Destination`（本地目录或 UNC 路径，凭据由 Windows 凭据管理器提供），再校验远端哈希并以 HTTP HEAD 确认描述文件里的地址返回 200；同一文件已存在且哈希一致时直接复用：

```powershell
.\tools\publish-folia-runtime.ps1 -Destination '\\server\share\static\package'
```

需要 Inno Setup 6 和 innounp。默认在 `%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe` 和 WinGet 的 innounp 位置查找，
也可以用环境变量 `SILLUNE_ISCC`、`SILLUNE_INNOUNP`（旧名 `LUME_ISCC`、`LUME_INNOUNP` 仍兼容） 指定。还需要上一节提到的 `wallpaper-runtime/mpv.exe`。

打包脚本要求源码在一个干净的 git 工作区里（它记录源码提交号），本地调试可加 `-AllowDirtySource`。默认按 x64 打包；加 `-TargetArchitecture arm64` 生成 ARM64 安装包。两种架构的安装包分别命名为 `SilluneSetup-<版本>-x64.exe` 与 `SilluneSetup-<版本>-arm64.exe`，各自只携带对应架构的任务栏核心。安装包不再重复携带 `ui-recovery/`，安装时从 `ui/` 复制生成，因此不再需要 `-IncludeWallpaperValidationRuntime`（加上则改为内嵌播放器）。在桌面繁忙、锁屏或无显示的环境里，合成类验收探针会偶发失败；仅供本地出包时可用 `-SkipAcceptanceProbes <探针名,...>` 跳过，跳过项会在验收说明里记为 `skipped-explicit`，正式发布不得使用：

```bat
cd native-rebuild
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\scripts\package-original-pages.ps1 ^
  -TargetArchitecture x64 -WallpaperValidationOnly -VerificationMode Quick -OutputDirectory <输出目录>
```

## 5. 重新生成音乐特效包（可选）

`native-rebuild/ui/music-visualizers/vendor/`、`ui/music-effects/reference/` 等目录里的 `.js`
是由同目录 `source/` 下的原始源码用 esbuild 0.25.12 生成的，生成脚本在 `native-rebuild/ui/tools/`。
直接使用已生成的文件即可构建；要修改特效时：

```bat
set SILLUNE_ESBUILD_PATH=<esbuild 0.25.12 的 node_modules/esbuild 目录>
node tools/extract-music-3d.mjs
node tools/extract-music-3d.mjs --check
```

各目录的 `manifest.json` 记录了所有输入和输出的 SHA-256，`--check` 会逐字节核对。

## 6. 目录结构

| 目录 | 内容 |
|---|---|
| `native-rebuild/apps/` | 各程序入口：shell（主程序）、launcher、music-host 等 |
| `native-rebuild/core/` | 与平台无关的模型与逻辑 |
| `native-rebuild/platform/windows/` | Windows 实现：窗口、壁纸、任务栏、组件、材质、音乐协议 |
| `native-rebuild/ui/` | 设置与音乐界面（WebView2 页面，原生 ES 模块，无需打包） |
| `native-rebuild/music-runtime/` | 在线音乐运行库、固定依赖清单与 Folia 适配器源码 |
| `native-rebuild/vendor/` | 随附的第三方代码与运行时 |
| `native-rebuild/tests/` | 单元测试与打包脚本 |
| `native-rebuild/packaging/` | Inno Setup 安装脚本 |
| `native-rebuild/cmake/` | CMake 模块 |
