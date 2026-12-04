#include <windows.h>
#include <cstdlib>
#include "platform/windows/desktop_icons/desktop_icons_guard.h"

int RunLauncher(int argc, wchar_t** argv) {
    (void)argc;
    (void)argv;
#ifndef SILLUNE_NATIVE_TESTING
    // The desktop-icons runtime reuses this small executable as a crash guard.
    // It waits for the shell process and restores desktop icons in Explorer,
    // which the shell itself cannot do after a crash or forced termination.
    // Smoke tests compile this entry point without the desktop-icons library.
    int exitCode = 0;
    if (sillune::platform::windows::desktop_icons_guard::RunIfRequested(exitCode))
        return exitCode;
#endif
    return 0;
}

#ifndef SILLUNE_NATIVE_TESTING
#if defined(_MSC_VER)
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    return RunLauncher(__argc, __wargv);
}
#else
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    return RunLauncher(0, nullptr);
}
#endif
#endif
