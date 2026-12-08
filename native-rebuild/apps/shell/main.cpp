#include <windows.h>
#include "apps/shell/desktop_application.h"
#include "platform/windows/desktop_icons/desktop_icons_guard.h"
#include "platform/windows/restart_watcher.h"
#include "platform/windows/shell_activation.h"
int RunShell(int argc, wchar_t** argv) {
    (void)argc; (void)argv;
#ifdef SILLUNE_NATIVE_TESTING
    return 0;
#else
    // The restart watcher must run before the single-instance check: it waits
    // for the old shell to exit and then starts a normal instance.
    const auto launch = sillune::platform::windows::CurrentShellLaunch();
    if (launch.kind == sillune::platform::windows::ShellLaunchKind::RestartAfter)
        return sillune::platform::windows::WaitThenRestartShell(launch.restartPid);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Fallback when SilluneLauncher.exe is absent: the runtime can spawn this
    // executable with the guard switch instead. This must run before the
    // single-instance check and any window creation.
    int guardExitCode = 0;
    if (sillune::platform::windows::desktop_icons_guard::RunIfRequested(guardExitCode))
        return guardExitCode;
    return RunDesktopApplication(GetModuleHandleW(nullptr));
#endif
}
#ifndef SILLUNE_NATIVE_TESTING
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return RunShell(0,nullptr); }
#endif
