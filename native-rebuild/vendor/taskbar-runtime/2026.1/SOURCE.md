# Lume Taskbar Core source

Lume Taskbar Core is built from TranslucentTB 2026.1 under GPL-3.0.

- Upstream repository: https://github.com/TranslucentTB/TranslucentTB
- Upstream tag: `2026.1`
- Pinned commit: `322e2b7395a51975150126276308b415970e080b`
- Lume patch: `lume-taskbar-core.patch`
- License: `LICENSE.md` (GPL-3.0)

The patch adds the `LUME_TASKBAR_CORE` build define, identifies the executable
as `Lume Taskbar Core`, forces a transparent desktop taskbar configuration,
disables all state-specific appearance overrides, hides the tray icon, disables
configuration saving and logging, suppresses the upstream welcome window, and
restores the stock taskbar synchronously when shutdown begins instead of waiting
for XAML teardown or the process-death fallback. These core configuration changes
remain gated by the build define. ExplorerTAP also retains the latest appearance
request while a taskbar frame's XAML background Fill initializes, saves the first
non-null original brush before applying it, and cancels callbacks on replacement
or removal. This is frame-local and does not change the COM ABI. The shipped
diagnostic build uses TAP API version 5; the appearance-only patch below is not
the complete input used for those binaries.

## Status protocol

The shell launches the core with `--lume-status-file "<absolute path>"`. The
token keeps its pre-rename spelling because it is the ABI implemented by the
pinned binaries; it is not a product name. Passing a renamed token starts the
core successfully but leaves it unable to publish readiness, which the shell
now reports as `core-status-missing` instead of an XAML attach timeout.

The core atomically replaces that file with a JSON report containing
`schemaVersion` (1), `pid`, `explorerPid`, `serviceReady`, `effectStatus`,
`taskbarType`, `stage`, `hresult`, `registeredTaskbars`, `backgrounds` and
`appliedTaskbars`. The shell rejects reports whose `pid` or `explorerPid` do not
match the current core and Explorer, and reports older than five seconds.
`--lume-status-probe "<path>"` writes a `protocol-probe` report before creating
any worker, hook or Explorer connection; the pinned payload test uses it to
prove the status protocol without integrating with Explorer.

`platform/windows/taskbar/taskbar_payload.h` owns both tokens. The shell passes
`TaskbarCoreStatusFileArgument`, `VerifyTaskbarPayload` rejects a core whose
image does not contain that exact UTF-16 token, and
`tools/build-taskbar-core.ps1` checks a freshly built binary for both tokens.
Change them only together with a rebuilt core and an updated manifest.

After the build, `tools/brand-taskbar-core.ps1` replaces every icon group in
`LumeTaskbarCore.exe` (x64 and arm64) with `packaging/lume.ico`, so the process
no longer shows the TranslucentTB artwork. Only icon resources change.

## Rebuild

1. Clone the upstream repository and checkout the pinned commit, including its
   submodules.
2. Apply `lume-taskbar-core.patch` with `git apply`, together with the complete
   Sillune diagnostics patch. The build script requires TAP API version 5 in
   `Common/constants.hpp` and `Common/lumestatus.hpp`; the appearance-only
   patch in this directory does not provide either.
3. Restore the solution's NuGet packages.
4. Install the vcpkg dependency union for both `x64-windows` and
   `arm64-windows`, plus `detours` and `wil` for the corresponding
   `*-windows-static` triplets. Use the upstream overlay ports in
   `vcpkg/ports`.
5. Run `tools/build-translucenttb-core.ps1` from the Lume repository with the
   required Visual Studio, vcpkg, UWP MSBuild and VC Runtime SDK paths.
   Then run `native-rebuild/tools/brand-taskbar-core.ps1 -Executable <exe>
   -Icon native-rebuild/packaging/lume.ico` for each architecture.

The build used MSBuild 17.14.40, MSVC 14.44.35207, Windows SDK 10.0.26100.0,
and vcpkg commit `84bab45d415d22042bd0b9081aea57f362da3f35`.

ExplorerTAP was rebuilt from `ExplorerTAP/ExplorerTAP.vcxproj` for x64 and
ARM64 with MSBuild 17.14.33 and MSVC 14.44.35207, using the pinned SDK,
Detours and WIL dependencies above and the upstream static CRT setting. Only
ExplorerTAP.dll changed in that step; the taskbar core executable was carried
over from the earlier diagnostics build. That build supplied TAP API version 5
and the status protocol in `Common/lumestatus.hpp`. The appearance-only
`lume-taskbar-core.patch` in this directory does not contain the diagnostics
patch, so it alone cannot reproduce the shipped binaries; a rebuild needs both.

`resources.pri` and the two splash assets are unmodified files from the
TranslucentTB 2026.1 portable payload. `settings.json` is retained for runtime
inventory compatibility, but a `LUME_TASKBAR_CORE` build ignores external
TranslucentTB settings and always uses the fixed Lume configuration.

The application-local Microsoft Visual C++ runtime dependency is documented
separately in `MSVC-RUNTIME-SOURCES.md`. Those signed Microsoft DLLs remain
unmodified and retain Microsoft's distribution terms; they are not part of
the GPL-licensed core sources.

Portable startup also requires the current user's registered Microsoft.VCLibs.140.00
(14.0.33519.0 or later) and Microsoft.UI.Xaml.2.8 (8.2310.30001.0 or later).
The core already adds these installed frameworks to its dynamic package graph.
Lume ships the original signed AppX packages under each architecture's
`frameworks/` directory and deploys missing frameworks on the taskbar worker,
for the current user, before starting the core. See `FRAMEWORKS-SOURCES.md`.
Existing healthy newer packages are retained. No Store/network connection is
required, and the core executable remains the same pinned upstream build.
