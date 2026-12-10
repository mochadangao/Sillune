#include "platform/windows/wallpaper/desktop_wallpaper_host.h"

#include "platform/windows/diagnostics/runtime_log.h"

#include <array>
#include <cwchar>

namespace sillune::platform::windows {

bool OwnedWindow(HWND window) {
    DWORD processId = 0;
    return window && IsWindow(window) &&
        GetWindowThreadProcessId(window, &processId) != 0 &&
        processId == GetCurrentProcessId();
}

void PumpHostMessages(HWND host) {
    if (!OwnedWindow(host)) return;
    MSG message{};
    while (PeekMessageW(&message, host, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

DesktopParent FindDesktopParent(bool refresh) {
    DesktopParent result;
    const auto progman = FindWindowW(L"Progman", nullptr);
    if (!progman) return result;
    const auto spawn = [&] {
        DWORD_PTR reply = 0;
        SendMessageTimeoutW(progman, 0x052C, 0xD, 1,
                            SMTO_ABORTIFHUNG | SMTO_NORMAL, 1000, &reply);
    };
    if (refresh) spawn();
    const auto discover = [&] {
        result = {};
        result.shellView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
        EnumWindows([](HWND top, LPARAM context) -> BOOL {
            auto& target = *reinterpret_cast<DesktopParent*>(context);
            const auto view = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
            if (view) {
                target.shellView = view;
                target.worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&result));
        if ((GetWindowLongPtrW(progman, GWL_EXSTYLE) & WS_EX_NOREDIRECTIONBITMAP) != 0 &&
            result.shellView) {
            const auto worker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
            if (worker) {
                result.worker = worker;
                result.parent = progman;
                result.raised = true;
                return;
            }
        }
        result.parent = result.worker;
    };
    discover();
    if (!result.parent && !refresh) {
        spawn();
        discover();
    }
    return result;
}

bool IsExpectedWindowParent(HWND window) {
    if (!window) return false;
    std::array<wchar_t, 64> className{};
    if (!GetClassNameW(window, className.data(), static_cast<int>(className.size()))) return false;
    return _wcsicmp(className.data(), L"WorkerW") == 0 ||
        _wcsicmp(className.data(), L"Progman") == 0;
}

WallpaperHostAttach AttachWallpaperHost(HWND host, const RECT& displayBounds,
                                        HWND verificationParent, bool show) {
    if (!OwnedWindow(host)) return WallpaperHostAttach::WindowLost;
    DesktopParent desktop;
    RECT target = displayBounds;
    if (verificationParent) {
        if (!OwnedWindow(verificationParent)) return WallpaperHostAttach::VerificationParentInvalid;
        desktop.parent = verificationParent;
        if (!GetClientRect(verificationParent, &target)) return WallpaperHostAttach::BoundsFailed;
    } else {
        // Explorer can hide or replace the wallpaper layer at any time (theme
        // or slideshow change, Explorer refresh, leaving some full screen
        // programs). A host left in a hidden or stale layer still "runs" while
        // the desktop shows the Windows wallpaper, so every check finds the
        // layer Explorer uses now, not just any WorkerW.
        const auto parent = GetParent(host);
        desktop = FindDesktopParent();
        if (desktop.parent && !IsWindowVisible(desktop.parent)) {
            const auto hidden = desktop.parent;
            desktop = FindDesktopParent(true);
            if (desktop.parent && !IsWindowVisible(desktop.parent)) {
                // The wallpaper layer is only ever ours to show.
                ShowWindow(desktop.parent, SW_SHOWNA);
                diag::Log("wallpaper", "desktop wallpaper layer was hidden; shown again");
            } else if (desktop.parent != hidden) {
                diag::Log("wallpaper", "desktop wallpaper layer was hidden; Explorer made a new one");
            }
        }
        if (!desktop.parent && IsExpectedWindowParent(parent) && IsWindowVisible(parent)) {
            // Mid-change Explorer may briefly have none: keep the current one.
            desktop.parent = parent;
            std::array<wchar_t, 64> className{};
            GetClassNameW(parent, className.data(), static_cast<int>(className.size()));
            desktop.raised = _wcsicmp(className.data(), L"Progman") == 0;
        }
        if (!desktop.parent) return WallpaperHostAttach::DesktopNotReady;
        if (parent && parent != desktop.parent && IsExpectedWindowParent(parent))
            diag::Log("wallpaper", "wallpaper moved to the current desktop wallpaper layer");
        RECT parentBounds{};
        if (!GetWindowRect(desktop.parent, &parentBounds)) return WallpaperHostAttach::BoundsFailed;
        OffsetRect(&target, -parentBounds.left, -parentBounds.top);
    }
    if (target.right <= target.left || target.bottom <= target.top)
        return WallpaperHostAttach::BoundsFailed;
    const bool reparent = GetParent(host) != desktop.parent;
    if (reparent) {
        auto style = GetWindowLongPtrW(host, GWL_STYLE);
        style = (style | WS_CHILD) & ~static_cast<LONG_PTR>(WS_POPUP);
        SetWindowLongPtrW(host, GWL_STYLE, style);
        auto extended = GetWindowLongPtrW(host, GWL_EXSTYLE);
        if (desktop.raised) extended |= WS_EX_LAYERED;
        else extended &= ~static_cast<LONG_PTR>(WS_EX_LAYERED);
        SetWindowLongPtrW(host, GWL_EXSTYLE, extended);
        if (desktop.raised && !SetLayeredWindowAttributes(host, 0, 255, LWA_ALPHA))
            return WallpaperHostAttach::Failed;
        SetLastError(ERROR_SUCCESS);
        if (!SetParent(host, desktop.parent) && GetLastError() != ERROR_SUCCESS)
            return WallpaperHostAttach::Failed;
    }
    RECT before{};
    const bool haveBounds = GetWindowRect(host, &before) != FALSE;
    if (haveBounds) MapWindowPoints(nullptr, desktop.parent, reinterpret_cast<POINT*>(&before), 2);
    const bool moved = !haveBounds || !EqualRect(&before, &target);
    const bool ownVisible = (GetWindowLongPtrW(host, GWL_STYLE) & WS_VISIBLE) != 0;
    if ((reparent || moved || ownVisible != show) &&
        !SetWindowPos(host, nullptr, target.left, target.top,
                      target.right - target.left, target.bottom - target.top,
                      SWP_NOZORDER | SWP_NOACTIVATE | (reparent ? SWP_FRAMECHANGED : 0) |
                          (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW)))
        return WallpaperHostAttach::Failed;
    if (desktop.raised && desktop.shellView) {
        if (GetWindow(host, GW_HWNDPREV) != desktop.shellView)
            SetWindowPos(host, desktop.shellView, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (desktop.worker && GetWindow(desktop.worker, GW_HWNDNEXT))
            SetWindowPos(desktop.worker, HWND_BOTTOM, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    if (GetParent(host) != desktop.parent) return WallpaperHostAttach::Failed;
    RECT actual{};
    if (!GetWindowRect(host, &actual)) return WallpaperHostAttach::Failed;
    MapWindowPoints(nullptr, desktop.parent, reinterpret_cast<POINT*>(&actual), 2);
    if (actual.left != target.left || actual.top != target.top ||
        actual.right != target.right || actual.bottom != target.bottom)
        return WallpaperHostAttach::Failed;
    return WallpaperHostAttach::Attached;
}

}  // namespace sillune::platform::windows
