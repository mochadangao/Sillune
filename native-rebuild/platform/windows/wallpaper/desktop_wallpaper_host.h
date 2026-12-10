#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace sillune::platform::windows {

// The Explorer window that currently owns the wallpaper layer. `raised` means
// the layer is Progman itself and the host must be layered above SHELLDLL_DefView.
struct DesktopParent {
    HWND parent = nullptr;
    HWND shellView = nullptr;
    HWND worker = nullptr;
    bool raised = false;
};

// Owns no window; safe to call from the thread that owns the host.
bool OwnedWindow(HWND window);
bool IsExpectedWindowParent(HWND window);
// Pumps only messages addressed to `host`, so an IPC wait cannot reenter the
// owning feature's other windows.
void PumpHostMessages(HWND host);
// Finds the WorkerW/Progman layer Explorer uses now. `refresh` asks Explorer to
// recreate the layer after a theme change or restart.
DesktopParent FindDesktopParent(bool refresh = false);

enum class WallpaperHostAttach {
    Attached,
    WindowLost,
    DesktopNotReady,
    BoundsFailed,
    VerificationParentInvalid,
    Failed,
};

// Parents and sizes a wallpaper host window to a display. Without a
// verification parent the host is attached to the live desktop layer; with one
// it is attached to that window, so tests never move the user's desktop.
WallpaperHostAttach AttachWallpaperHost(HWND host, const RECT& displayBounds,
    HWND verificationParent, bool show);

}  // namespace sillune::platform::windows
