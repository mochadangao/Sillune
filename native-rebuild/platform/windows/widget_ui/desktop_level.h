#pragma once
#include <windows.h>
#include "platform/windows/sillune_window_ids.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include <cwchar>

namespace sillune::platform::windows::desktop_level {
// Desktop widgets sit directly above Explorer's desktop host. That host can
// change after a widget was shown: a late desktop during boot, a wallpaper's
// 0x052C WorkerW split on Win10/early Win11, or an Explorer restart. Widgets
// restack themselves when they receive Message().
inline UINT Message() {
    static const UINT message = RegisterWindowMessageW(L"Sillune.DesktopLevel.v1");
    return message;
}
// Explorer's control-message sink. Folder windows and file dialogs parent
// their icon view to one, and while they navigate it is briefly a top-level
// window: hidden near the top of the z-order, or visible with nonempty bounds.
// It is neither the desktop nor an application, so it must never become an
// anchor for moving visible desktop content.
inline bool NotificationSink(HWND window) {
    wchar_t name[32]{};
    return GetClassNameW(window,name,32) && wcscmp(name,L"CtrlNotifySink")==0;
}
// Explorer keeps the desktop's icon view in Progman or a WorkerW. Any other
// top-level window that parents a SHELLDLL_DefView (a navigating folder
// window's sink, an old-style file dialog) is not the desktop: taken for it,
// widgets and the Dock restack above that window, over every application.
// A window of this process may stand in for the host: isolated tests have no
// Explorer of their own.
inline bool HostsDesktopIcons(HWND window) {
    if (!FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr) || NotificationSink(window)) return false;
    DWORD pid = 0, shell = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId()) return true;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    wchar_t name[16]{};
    return shell && pid == shell && GetClassNameW(window, name, 16) &&
        (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW"));
}
inline HWND Host() {
    HWND host = nullptr;
    EnumWindows([](HWND window, LPARAM out) -> BOOL {
        if (!HostsDesktopIcons(window)) return TRUE;
        *reinterpret_cast<HWND*>(out) = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&host));
    // Before the icon view exists, stay above the shell window: HWND_BOTTOM
    // would leave the widget behind Progman once Explorer finishes starting.
    return host ? host : GetShellWindow();
}
inline bool IsDesktopWidget(HWND window) {
    if (GetPropW(window, sillune::window_ids::DesktopWidgetProp)) return true;
    wchar_t name[64]{};
    return GetClassNameW(window, name, 64) && sillune::window_ids::HasDesktopClassPrefix(name);
}
// The widget a glass surface or click-through display window draws for.
inline HWND SurfaceOwner(HWND window) {
    if (const auto owner = GetPropW(window, sillune::window_ids::GlassSurfaceOwnerProp)) return reinterpret_cast<HWND>(owner);
    return reinterpret_cast<HWND>(GetPropW(window, sillune::window_ids::DesktopCompanionOwnerProp));
}
// Sillune's desktop layer: its widgets, their glass surfaces and display
// windows, which sit right below each owner. Hidden windows do not separate the layer.
inline bool InDesktopLayer(HWND window) {
    if (!IsWindowVisible(window)) return true;
    // Another Sillune process counts too: taken for applications, two instances
    // would keep pushing their widgets below each other.
    if (IsDesktopWidget(window)) return true;
    const HWND owner = SurfaceOwner(window);
    return owner && IsDesktopWidget(owner);
}
inline bool AtBottom(HWND window) { return GetPropW(window, sillune::window_ids::DesktopBottomProp) != nullptr; }
// Fixed bands inside the desktop layer, bottom to top: decorations that only
// show (the spectrum), ordinary widgets, the icon organizer, the Dock. A click
// reorders windows within a band only, so a widget never covers the icons or
// the Dock it happens to overlap. Surfaces share their owner's band.
enum class Band { Bottom = 0, Widget = 1, Shelf = 2, Dock = 3 };
inline Band BandOf(HWND window) {
    if (const HWND owner = SurfaceOwner(window)) window = owner;
    if (AtBottom(window)) return Band::Bottom;
    if (sillune::window_ids::IsClass(window, sillune::window_ids::DockIconsClass) ||
        sillune::window_ids::IsClass(window, sillune::window_ids::DockBarClass)) return Band::Dock;
    if (GetPropW(window, sillune::window_ids::DesktopShelfProp)) return Band::Shelf;
    return Band::Widget;
}
// The window itself or one of its own surfaces.
inline bool SameFamily(HWND window, HWND other) { return other == window || SurfaceOwner(other) == window; }
// The lowest visible window of a higher band in the layer above `host`: a
// window of `window`'s band belongs directly below it (and its surfaces).
inline HWND BandCeiling(HWND window, HWND host) {
    if (!host) return nullptr;
    const auto band = BandOf(window);
    for (HWND above = GetWindow(host, GW_HWNDPREV); above && InDesktopLayer(above); above = GetWindow(above, GW_HWNDPREV)) {
        if (!IsWindowVisible(above) || SameFamily(window, above)) continue;
        if (BandOf(above) > band) return above;
    }
    return nullptr;
}
// A window of a higher band lies below `window` inside the layer.
inline bool BandViolated(HWND window, HWND host) {
    if (!host) return false;
    const auto band = BandOf(window);
    for (HWND above = GetWindow(host, GW_HWNDPREV); above && above != window && InDesktopLayer(above);
         above = GetWindow(above, GW_HWNDPREV))
        if (IsWindowVisible(above) && !SameFamily(window, above) && BandOf(above) > band) return true;
    return false;
}
// An application window (Sillune's manager included) lies over part of `window`.
inline bool CoveredByApplication(HWND window) {
    RECT bounds{};
    if (!GetWindowRect(window, &bounds)) return false;
    for (HWND above = GetWindow(window, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        if (!IsWindowVisible(above) || IsIconic(above) || InDesktopLayer(above)) continue;
        if (GetWindowLongW(above, GWL_EXSTYLE) & (WS_EX_TOPMOST | WS_EX_TRANSPARENT)) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(above, &pid);
        // A widget's own popups (menu, editor) and glass do not cover it.
        if (pid == GetCurrentProcessId() && (GetWindow(above, GW_OWNER) == window || SurfaceOwner(above))) continue;
        RECT other{}, overlap{};
        if (GetWindowRect(above, &other) && IntersectRect(&overlap, &bounds, &other)) return true;
    }
    return false;
}
inline bool Above(HWND window, HWND other) {
    if (!window || !other) return false;
    for (HWND below = GetWindow(window, GW_HWNDNEXT); below; below = GetWindow(below, GW_HWNDNEXT))
        if (below == other) return true;
    return false;
}
inline thread_local HWND foregroundDesktop = nullptr;
inline bool IsDesktopForegroundWindow(HWND window, HWND host) {
    if (!window || !host) return false;
    if (window == host || GetAncestor(window, GA_ROOT) == host) return true;
    DWORD shellPid = 0, hostPid = 0, windowPid = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shellPid);
    GetWindowThreadProcessId(host, &hostPid);
    GetWindowThreadProcessId(window, &windowPid);
    wchar_t name[32]{};
    return shellPid && shellPid == hostPid && shellPid == windowPid &&
        GetClassNameW(window, name, 32) && (!wcscmp(name, L"Progman") || !wcscmp(name, L"WorkerW"));
}
inline bool OwnDesktopInteraction(HWND window) {
    window=GetAncestor(window,GA_ROOT);
    for(unsigned depth=0;window&&depth<16;++depth) {
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);
        if(pid!=GetCurrentProcessId())return false;
        // The tray callback window is Sillune's own shell surface. A tray click
        // makes it the foreground before the panel opens; taken for anything
        // else, that click ends the desktop interaction and every component
        // restacks under a desktop host raised by Show Desktop (its last
        // ceiling lies below the host), where it stays until the desktop comes
        // back. The panel is owned by this window, so it inherits the same
        // continuation through the owner walk.
        if(sillune::window_ids::IsClass(window,sillune::window_ids::TrayClass))return true;
        const auto found=window_layer::windows.find(window);
        if(found!=window_layer::windows.end()) {
            if(window_layer::ResidentDesktop(found->second))return true;
            if(found->second.owner){window=found->second.owner;continue;}
        }
        if(IsDesktopWidget(window))return true;
        const HWND surfaceOwner=SurfaceOwner(window);
        window=surfaceOwner?surfaceOwner:GetWindow(window,GW_OWNER);
    }
    return false;
}
// Isolated policy tests run without Explorer; production identifies the shell
// by its process.
inline thread_local DWORD shellProcessOverride = 0;
inline DWORD ShellProcessId() {
    if (shellProcessOverride) return shellProcessOverride;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetShellWindow(), &pid);
    return pid;
}
// Explorer's desktop menu is a classic #32768 popup on older builds and a XAML
// island host on Windows 11; Xaml_WindowedPopupClass carries its submenus.
// Only the shell's own menus qualify: a menu from an application must not
// continue the desktop interaction.
inline constexpr wchar_t ClassicMenuClass[] = L"#32768";
inline constexpr wchar_t DesktopMenuXamlClass[] = L"XamlExplorerHostIslandWindow_WASDK";
inline constexpr wchar_t XamlHostClass[] = L"XamlExplorerHostIslandWindow";
inline constexpr wchar_t XamlPopupClass[] = L"Xaml_WindowedPopupClass";
inline bool IsDesktopContextMenu(HWND window) {
    if (!window) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    const DWORD shell = ShellProcessId();
    if (!pid || !shell || pid != shell) return false;
    wchar_t name[64]{};
    return GetClassNameW(window, name, 64) &&
        (!lstrcmpiW(name, ClassicMenuClass) || !lstrcmpiW(name, DesktopMenuXamlClass) ||
         !lstrcmpiW(name, XamlHostClass) || !lstrcmpiW(name, XamlPopupClass));
}
// A shell menu owned by the desktop host is part of the desktop interaction
// even before the first foreground change was observed: Sillune may start while
// the desktop already has the foreground.
inline bool IsMenuOwnedByDesktop(HWND window, HWND host) {
    if (!window || !host) return false;
    DWORD menuPid = 0;
    GetWindowThreadProcessId(window, &menuPid);
    HWND owner = GetWindow(window, GW_OWNER);
    for (unsigned depth = 0; owner && depth < 16; ++depth, owner = GetWindow(owner, GW_OWNER)) {
        if (owner != host && !IsChild(host, owner) && !IsDesktopForegroundWindow(owner, host) &&
            !HostsDesktopIcons(owner)) continue;
        DWORD ownerPid = 0;
        GetWindowThreadProcessId(owner, &ownerPid);
        if (menuPid && menuPid == ownerPid) return true;
    }
    return false;
}
// The taskbar on every monitor and its tray overflow (Windows 11, Windows 10).
inline constexpr wchar_t TaskbarClass[] = L"Shell_TrayWnd";
inline constexpr wchar_t SecondaryTaskbarClass[] = L"Shell_SecondaryTrayWnd";
inline constexpr wchar_t TrayOverflowXamlClass[] = L"TopLevelWindowForOverflowXamlIsland";
inline constexpr wchar_t TrayOverflowClass[] = L"NotifyIconOverflowWindow";
inline bool IsTaskbarClass(HWND window) {
    wchar_t name[64]{};
    return GetClassNameW(window, name, 64) &&
        (!lstrcmpiW(name, TaskbarClass) || !lstrcmpiW(name, SecondaryTaskbarClass) ||
         !lstrcmpiW(name, TrayOverflowXamlClass) || !lstrcmpiW(name, TrayOverflowClass));
}
// The taskbar, Start, search and the tray flyouts are the shell's own surfaces,
// not applications. Show Desktop leaves the desktop raised while one of them
// has the foreground: only an application window ends it. Taken for an
// application, such a surface would end the desktop interaction and every
// component would restack below the windows Explorer covered, which lie under
// the raised desktop.
// Only for the shell's own desktop: the stand-in host of an isolated test has
// no shell surfaces unless the test names its process as the shell.
inline bool IsShellSurfaceOfDesktop(HWND window, HWND host) {
    if (!window || !host) return false;
    const DWORD shell = ShellProcessId();
    DWORD hostPid = 0;
    GetWindowThreadProcessId(host, &hostPid);
    if (!shell || hostPid != shell) return false;
    // A flyout the taskbar owns counts as the taskbar.
    const HWND rootOwner = GetAncestor(window, GA_ROOTOWNER);
    const HWND surface = rootOwner ? rootOwner : window;
    DWORD surfacePid = 0;
    GetWindowThreadProcessId(surface, &surfacePid);
    if (surfacePid == shell) {
        // By class: a File Explorer window of the same process is an application.
        return IsTaskbarClass(surface);
    }
    // Start, search and the notification centre run in the shell's helper processes.
    return window_layer::ShellSurface(window);
}
inline bool IsDesktopInteractionForeground(HWND window,HWND host) {
    // Opening a widget's or the desktop's menu continues an existing desktop
    // interaction. It does not bring back applications that Explorer covered
    // with Win+D. A menu reached from an application must not create that
    // exemption.
    if(IsDesktopForegroundWindow(window,host))return true;
    if(!host)return false;
    if(IsDesktopContextMenu(window)&&(foregroundDesktop==host||IsMenuOwnedByDesktop(window,host)))return true;
    // Nor does a click on the taskbar or on Start end it; like a menu, a shell
    // surface reached from an application creates no exemption.
    if(foregroundDesktop==host&&IsShellSurfaceOfDesktop(window,host))return true;
    // A hidden window shows no application the user switched to. Tray callback
    // windows take the foreground right before their menu opens (any process's
    // icon; this process's own tray included), and Show Desktop keeps the
    // desktop raised. Ending the interaction there restacks every component
    // under the covered windows, below the raised host, where it stays hidden
    // until the desktop comes back. The shell's own process stays an
    // application outside its taskbar surfaces: a hidden shell window is a
    // handoff, not a tray callback.
    DWORD hiddenPid=0;
    if(window)GetWindowThreadProcessId(window,&hiddenPid);
    if(foregroundDesktop==host&&window&&!IsWindowVisible(window)&&hiddenPid!=ShellProcessId())return true;
    // A topmost window is an overlay, not an application the user switched to:
    // the application ceiling scan never takes one either. Electron's tray menu
    // (Orca) and custom Win32 tray menus (Tools3000) take the foreground as
    // visible topmost tool windows while Show Desktop keeps the desktop
    // raised; ending the interaction there restacks every component under the
    // covered windows, behind the raised host. Taskbar surfaces keep their own
    // rule above: they continue only while the host belongs to the shell.
    if(foregroundDesktop==host&&window&&!IsTaskbarClass(window)&&
       (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST))return true;
    return foregroundDesktop==host&&OwnDesktopInteraction(window);
}
inline bool DesktopForeground(HWND host = Host()) {
    const HWND foreground = GetForegroundWindow();
    if (!host) return false;
    return foregroundDesktop == host || IsDesktopForegroundWindow(foreground, host);
}
// Explorer can temporarily rise above the manager during desktop transitions.
// The manager remains a ceiling even when it is below the selected host.
inline HWND ManagerCeiling() {
    HWND result = nullptr;
    EnumWindows([](HWND window, LPARAM out) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId() || !IsWindowVisible(window) || IsIconic(window)) return TRUE;
        wchar_t name[64]{};
        if (GetClassNameW(window, name, 64) && wcscmp(name, sillune::window_ids::ManagerClass) == 0)
            *reinterpret_cast<HWND*>(out) = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    if (!result) return nullptr;
    const HWND manager = result;
    for (HWND below = GetWindow(manager, GW_HWNDNEXT); below; below = GetWindow(below, GW_HWNDNEXT))
        if (IsWindowVisible(below) && GetPropW(below, sillune::window_ids::GlassSurfaceOwnerProp) == manager) result = below;
    return result;
}
// Every normal application is a ceiling, including one Explorer temporarily
// moved below the desktop host. Never exempt an entire process: manager windows
// in this process must still cover its desktop widgets.
inline HWND ApplicationCeiling(HWND host) {
    struct Scan { HWND host, last; bool desktop; } scan{host, nullptr, DesktopForeground(host)};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& s = *reinterpret_cast<Scan*>(data);
        if (s.desktop && window == s.host) return FALSE;
        if (window == s.host || !IsWindowVisible(window) || IsIconic(window) || InDesktopLayer(window) ||
            window_layer::DesktopFamily(window) || window_layer::ShellDesktop(window) || NotificationSink(window) ||
            (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST)) return TRUE;
        DWORD cloak = 0; RECT bounds{};
        if (!GetWindowRect(window, &bounds) || IsRectEmpty(&bounds) ||
            (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloak, sizeof(cloak))) && cloak)) return TRUE;
        s.last = window; return TRUE;
    }, reinterpret_cast<LPARAM>(&scan));
    return scan.last;
}
// A settings panel marks its window as sitting over the desktop layer: it is
// an editor of a widget, not part of the layer. A restack computed while the
// panel was hidden (hidden windows do not separate the layer) would otherwise
// leave the panel under the widgets; the restack message reaches this window
// too, so it rejoins the top of the layer after the widgets were placed.
inline bool AboveLayerWindow(HWND window) {
    return window &&
        GetPropW(window, sillune::window_ids::LayerAboveProp) != nullptr;
}
inline void PlaceAboveLayer(HWND window, bool show) {
    if (!window || window_layer::Suppressed(window)) return;
    // Walk up from the desktop host: the last visible layer window is the
    // anchor the panel is inserted after; the first window of another process
    // above the layer is an application and becomes the ceiling, so the panel
    // never rises over one. Sillune's own editors are skipped: a widget
    // restacked over the panel must not push it down.
    HWND anchor = nullptr;
    for (HWND above = GetWindow(Host(), GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
        if (!IsWindowVisible(above)) continue;
        if (InDesktopLayer(above)) {
            anchor = above;
            continue;
        }
        DWORD pid = 0;
        GetWindowThreadProcessId(above, &pid);
        if (pid == GetCurrentProcessId()) continue;
        // Directly below the first application above the layer.
        anchor = above;
        break;
    }
    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER |
                       (show ? SWP_SHOWWINDOW : 0);
    SetWindowPos(window, anchor ? anchor : HWND_TOP, 0, 0, 0, 0, flags);
}
// Directly below a widget: its display window, then its glass.
inline void KeepOwnedGlassBelow(HWND owner) {
    struct Search { HWND owner, glass, display; } search{owner, nullptr, nullptr};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& result = *reinterpret_cast<Search*>(data);
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId()) return TRUE;
        if (!result.glass && GetPropW(window, sillune::window_ids::GlassSurfaceOwnerProp) == result.owner) result.glass = window;
        if (!result.display && GetPropW(window, sillune::window_ids::DesktopCompanionOwnerProp) == result.owner)
            result.display = window;
        return !(result.glass && result.display);
    }, reinterpret_cast<LPARAM>(&search));
    HWND above = owner;
    for (const HWND surface : {search.display, search.glass}) {
        if (!surface || !IsWindowVisible(surface)) continue;
        if (GetWindow(above, GW_HWNDNEXT) != surface) {
            const bool otherThread = GetWindowThreadProcessId(surface, nullptr) != GetCurrentThreadId();
            if (surface == search.glass && otherThread) {
                // WGC can block this worker in a compositor RPC. Waiting for
                // its window procedure here freezes every desktop component.
                // The worker resolves its current family order when it resumes;
                // repeated Explorer events leave at most one request queued.
                if (!GetPropW(surface, sillune::window_ids::GlassRestackPendingProp)) {
                    const bool marked = SetPropW(surface, sillune::window_ids::GlassRestackPendingProp,
                        reinterpret_cast<HANDLE>(1)) != FALSE;
                    if (!PostMessageW(surface, sillune::window_ids::GlassRestackMessage, 0, 0) && marked)
                        RemovePropW(surface, sillune::window_ids::GlassRestackPendingProp);
                }
            } else {
                SetWindowPos(surface, above, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER |
                    (otherThread ? SWP_ASYNCWINDOWPOS : 0));
            }
        }
        above = surface;
    }
}
// Set while Place() restacks, so Changing() lets that move through.
inline thread_local HWND placingWindow = nullptr;
// Retained for existing callers; selection never grants cross-application order.
inline thread_local HWND selectedWidget = nullptr;
inline void RequestAll(bool immediate = false);
// Ignore implicit activation/owned-popup reorders. Place() and a direct
// Select() authorize only their own HWND, including during nested messages.
inline void Changing(LPARAM l) {
    auto* position = reinterpret_cast<WINDOWPOS*>(l);
    if (position && position->hwnd != placingWindow && !(position->flags & SWP_NOZORDER))
        position->flags |= SWP_NOZORDER;
}
// An owned popup (search box, title editor) sits directly above its owner,
// not at the top of the Z-order where it would float over other programs.
inline void KeepAbove(HWND popup, HWND owner) {
    const HWND above = GetWindow(owner, GW_HWNDPREV);
    if (above != popup)
        SetWindowPos(popup, above ? above : HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}
struct PlacementScope {
    HWND previous;
    explicit PlacementScope(HWND current) : previous(placingWindow) { placingWindow = current; }
    ~PlacementScope() { placingWindow = previous; }
};
// raise: move to the top of the window's band even when it already sits in it.
inline void Place(HWND window, bool show, bool raise = false);
// A click only changes order inside the desktop band, never above applications.
inline void Select(HWND window) {
    if (!IsDesktopWidget(window) || !IsWindowVisible(window) || AtBottom(window)) return;
    selectedWidget = window;
    Place(window, false, true);
}
// A click on a Sillune desktop surface that is not a widget (the Dock): a widget
// lifted over an application returns to the desktop layer.
inline void Deselect() {
    if (!selectedWidget) return;
    selectedWidget = nullptr;
    RequestAll();
}
inline void ManagerSelected() {
    selectedWidget = nullptr;
    RequestAll();
}
inline void Forget(HWND window) {
    if (selectedWidget == window) selectedWidget = nullptr;
}
// A hidden, unowned normal window gives desktop restorations a concrete
// insert-after sibling even when Explorer is the highest non-topmost window.
// Creation places a top-level window at the top of its normal band without
// showing or activating it. Keep it until Explorer moves above it; recreating
// it after every placement would feed the Dock's create/destroy event hooks.
class DesktopPlacementAnchor {
public:
    ~DesktopPlacementAnchor() { Reset(); }
    HWND Get() const { return window_; }
    void Reset() {
        const HWND old = window_; window_ = nullptr;
        if (old && IsWindow(old) && GetWindowThreadProcessId(old, nullptr) == GetCurrentThreadId())
            DestroyWindow(old);
    }
    HWND AboveHost(HWND host) {
        if (!host || !IsWindow(host)) return nullptr;
        if (Valid(host)) return window_;
        if (!Owned()) {
            Reset();
            window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC",
                L"Sillune desktop placement anchor", WS_POPUP | WS_DISABLED,
                0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        }
        // Show Desktop (Win+D) raises Explorer to the top of the normal band,
        // and a window this background process creates or raises with
        // HWND_TOP stays below it. Leaving the topmost band is always honoured
        // and lands at the top of the normal band: above the raised desktop.
        if (Owned() && !Valid(host)) {
            constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
            SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, flags);
            SetWindowPos(window_, HWND_NOTOPMOST, 0, 0, 0, 0, flags);
        }
        if (!Valid(host)) Reset();
        return window_;
    }
private:
    bool Owned() const {
        return window_ && IsWindow(window_) && GetWindowThreadProcessId(window_, nullptr) == GetCurrentThreadId();
    }
    bool Valid(HWND host) const {
        return window_ && IsWindow(window_) &&
            GetWindowThreadProcessId(window_, nullptr) == GetCurrentThreadId() &&
            !IsWindowVisible(window_) && !GetWindow(window_, GW_OWNER) &&
            !(GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_TOPMOST) && Above(window_, host);
    }
    HWND window_ = nullptr;
};
inline thread_local DesktopPlacementAnchor desktopPlacementAnchor;
// Placement is a z-order request. Windows refuses it when the insert-after
// window belongs to a higher-integrity or protected process (a system overlay
// sitting right above the desktop), and the refusal covers the whole call --
// including its show -- with ERROR_ACCESS_DENIED. Fall back to the desktop
// host only. If that also fails, hide instead of trying higher applications.
inline bool RequestPlacement(HWND window, HWND anchor, UINT flags, HWND host) {
    if(anchor&&anchor!=HWND_BOTTOM&&anchor!=HWND_TOPMOST&&anchor!=HWND_NOTOPMOST&&
       (GetWindowLongPtrW(anchor,GWL_EXSTYLE)&WS_EX_TOPMOST)) {
        const HWND ceiling=ApplicationCeiling(host);
        anchor=ceiling?ceiling:HWND_TOP;
    }
    if (!(flags & SWP_NOZORDER) && anchor == HWND_TOP && host && DesktopForeground(host)) {
        if (const HWND ceiling = ApplicationCeiling(host)) anchor = ceiling;
        else if (const HWND sibling = desktopPlacementAnchor.AboveHost(host)) {
            // Creating the sibling can dispatch messages. A newly raised app
            // remains the upper boundary even if desktop state changed meanwhile.
            const HWND currentCeiling = ApplicationCeiling(host);
            anchor = currentCeiling ? currentCeiling : sibling;
        }
    }
    if (SetWindowPos(window, anchor, 0, 0, 0, 0, flags)) return true;
    // The desktop host keeps the window in its own layer (below applications),
    // so it is the correct fallback; walking up would insert the widget under
    // some application and leave it above the ones below that.
    if (host && host != anchor && SetWindowPos(window, host, 0, 0, 0, 0, flags)) return true;
    // Failure cannot grant permission to rise above a protected/system anchor.
    // Only a caller that asked to show the window may hide it on refusal: a
    // pure restack (no SWP_SHOWWINDOW) must never take a visible widget off the
    // desktop, and the Dock's click restack reaches here through Deselect().
    if (flags & SWP_SHOWWINDOW)
        SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, (flags & ~SWP_SHOWWINDOW) | SWP_HIDEWINDOW);
    return false;
}
inline void Place(HWND window, bool show, bool raise) {
    PlacementScope scope(window);
    if(show&&window_layer::Suppressed(window))window_layer::WantVisible(window);
    if (window_layer::Suppressed(window)) return;
    // Calendar/weather own even-hidden topmost tooltip windows. Windows must
    // not reorder that owner group as a side effect of moving a glass/widget.
    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER |
                       (show ? SWP_SHOWWINDOW : 0);
    const HWND host = Host();
    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST)
        SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, flags & ~SWP_SHOWWINDOW);
    HWND ceiling = ApplicationCeiling(host);
    if(selectedWidget && selectedWidget!=window && IsWindowVisible(selectedWidget) &&
       BandOf(selectedWidget)==BandOf(window) && (!ceiling || !Above(selectedWidget,ceiling)))ceiling=selectedWidget;
    // Show Desktop raises Explorer above still-visible application windows.
    // Those covered windows are no longer a ceiling until an app is restored.
    if (DesktopForeground(host) && Above(host, ceiling)) ceiling = nullptr;
    if (!host) { RequestPlacement(window, HWND_BOTTOM, flags, nullptr); KeepOwnedGlassBelow(window); return; }
    if (AtBottom(window)) {
        // Right below the lowest of Sillune's other desktop windows (Dock, widgets,
        // their glass), found walking up from the host. Inserting after one of
        // our own windows cannot be refused; inserting after a foreign window
        // above the host (a wallpaper or overlay) can be, and the usual
        // walk-up fallback would then lift this clear window over the Dock and
        // even over applications. Stop at the first application window.
        HWND anchor = nullptr, first = nullptr;
        for (HWND above = GetWindow(host, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
            if (SameFamily(window, above)) continue;
            if (!IsWindowVisible(above)) continue;
            if (!first) first = above;
            DWORD pid = 0;
            GetWindowThreadProcessId(above, &pid);
            if (pid == GetCurrentProcessId()) {
                if (InDesktopLayer(above)) { anchor = above; break; }
                continue;
            }
            if ((GetWindowLongW(above, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) break;
        }
        if (!anchor) anchor = first;
        if (ceiling && (!anchor || Above(anchor, ceiling))) anchor = ceiling;
        // Already directly below the anchor: leave the order alone.
        HWND below = anchor ? GetWindow(anchor, GW_HWNDNEXT) : nullptr;
        while (below && below != window && !IsWindowVisible(below)) below = GetWindow(below, GW_HWNDNEXT);
        if (!anchor || below == window) {
            if (show) RequestPlacement(window, nullptr, flags | SWP_NOZORDER, host);
            KeepOwnedGlassBelow(window);
            return;
        }
        // Never fall back to a higher anchor: keep the order rather than rise.
        RequestPlacement(window, anchor, flags, host);
        KeepOwnedGlassBelow(window);
        return;
    }
    // Already in the layer directly above the host, under every window of a
    // higher band: leave the order alone. Inserting after the window above
    // the host would put the widget below its own glass surface, and the
    // surface would then jump back (flicker).
    const bool reorder = raise || BandViolated(window, host);
    HWND after = GetWindow(host, GW_HWNDPREV);
    for (; after && InDesktopLayer(after); after = GetWindow(after, GW_HWNDPREV)) {
        if (after != window || Above(window, ceiling) || reorder) continue;
        if (show && !IsWindowVisible(window)) {
            // ShowWindow(SW_SHOWNA) raises a hidden top-level window to the
            // top of the normal band. That would put a recovered Dock above
            // the manager even though its layer slot was below it. Show it
            // explicitly below the ceiling (or its previous upper neighbor)
            // instead, so a recovery never changes the layer.
            const HWND anchor = ceiling ? ceiling : GetWindow(window, GW_HWNDPREV);
            RequestPlacement(window, anchor, flags | SWP_SHOWWINDOW, host);
        } else if (show) {
            RequestPlacement(window, nullptr, flags | SWP_NOZORDER, host);
        }
        KeepOwnedGlassBelow(window);
        return;
    }
    // Below a higher band (the organizer, the Dock): directly under its
    // lowest window. Inserting after one of our own windows cannot be refused.
    if (const HWND upper = BandCeiling(window, host); upper && (!ceiling || !Above(upper, ceiling))) {
        RequestPlacement(window, upper, flags, host);
        KeepOwnedGlassBelow(window);
        return;
    }
    // Otherwise join the top of that layer, above every glass surface in it.
    // A non-topmost window cannot be inserted after a topmost one (Windows
    // ignores that); the top of the normal band is the same place.
    if (ceiling && (!after || Above(after, ceiling))) after = ceiling;
    const bool band = !after || (GetWindowLongW(after, GWL_EXSTYLE) & WS_EX_TOPMOST);
    // While the desktop is shown (Win+D, taskbar corner) Explorer holds the
    // foreground and Windows ignores HWND_TOP from a background process, so
    // the widget would stay under the raised desktop. Inserting after the
    // window directly above the host is still honoured.
    RequestPlacement(window, band ? HWND_TOP : after, flags, host);
    KeepOwnedGlassBelow(window);
}
inline thread_local bool restackingDesktop = false;
namespace detail {
inline void RequestAllImpl(bool immediate, HWND (WINAPI* foreground)()) {
    // Explorer may raise the desktop during Win+D before queued widget
    // messages or the fallback timer run. Our own UI-thread windows can
    // repair their order now; never wait on another window/render thread.
    const bool direct = immediate && !restackingDesktop;
    struct Scope {
        bool previous;
        explicit Scope(bool value) : previous(restackingDesktop) { if (value) restackingDesktop = true; }
        ~Scope() { restackingDesktop = previous; }
    } scope(direct);
    struct Request { bool direct; HWND (WINAPI* foreground)(); } request{direct, foreground};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        const auto& request = *reinterpret_cast<Request*>(data);
        DWORD pid = 0;
        const DWORD thread = GetWindowThreadProcessId(window, &pid);
        // The settings panel takes part too but is not a desktop widget: it
        // only repairs its own z-order and never starts a desktop restack.
        const bool aboveLayer = AboveLayerWindow(window);
        if (pid != GetCurrentProcessId() || (!IsWindowVisible(window) && !window_layer::WantsDesktop(window)) ||
            (!aboveLayer && !IsDesktopWidget(window))) return TRUE;
        if (request.direct && thread == GetCurrentThreadId() && IsDesktopInteractionForeground(request.foreground(), Host()))
            SendMessageW(window, Message(), 0, 0);
        else PostMessageW(window, Message(), 0, 0);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&request));
}
} // namespace detail
inline void RequestAll(bool immediate) { detail::RequestAllImpl(immediate, &GetForegroundWindow); }

// Watches Explorer for desktop host changes and asks widgets to restack.
// Owned by the UI thread; it relies on that thread's message loop.
class Watcher {
public:
    Watcher() = default;
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;
    ~Watcher() { Stop(); }
    bool Start(HINSTANCE instance, bool protectFullscreen = true) {
        if (window_) return true;
        if (current_) return false;
        WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.hInstance = instance;
        wc.lpfnWndProc = Procedure; wc.lpszClassName = L"SilluneLevelWatch";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
        // HWND_MESSAGE would not receive Explorer's TaskbarCreated broadcast.
        window_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP,
                                  0, 0, 0, 0, nullptr, nullptr, instance, this);
        if (!window_) return false;
        current_ = this;
        window_layer::applicationCeiling=[] { return ApplicationCeiling(Host()); };
        window_layer::desktopForeground=[] { return DesktopForeground(Host()); };
        window_layer::placement=[](HWND window, bool show) { PlaceAboveLayer(window, show); };
        window_layer::Start(protectFullscreen);
        // Sillune can start while the desktop already has the foreground; the
        // next foreground change would then be the desktop's own menu.
        if (const HWND host = Host(); host && DesktopVisibleInFront(host)) foregroundDesktop = host;
        SetTimer(window_, PolicyTimer, 250, nullptr);
        Hook();
        // A clicked widget is lifted above other windows. Once the user moves on
        // to anything else, it returns to the desktop layer; otherwise closing or
        // minimizing that other window would reveal the widget over the user's work.
        foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, Foreground, 0, 0,
                                          WINEVENT_OUTOFCONTEXT);
        locationHook_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, Location, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        Sweep();
        return true;
    }
    void Stop() {
        if (current_ == this) {
            window_layer::Stop();
            desktopPlacementAnchor.Reset();
        }
        foregroundDesktop = nullptr;
        if (hook_) { UnhookWinEvent(hook_); hook_ = nullptr; }
        if (foregroundHook_) { UnhookWinEvent(foregroundHook_); foregroundHook_ = nullptr; }
        if (locationHook_) { UnhookWinEvent(locationHook_); locationHook_ = nullptr; }
        if (window_) { DestroyWindow(window_); window_ = nullptr; }
        if (current_ == this) current_ = nullptr;
    }
private:
    // Sign-in can start Sillune before Windows activates any window: the
    // foreground is null (or only a shell surface) while Explorer has already
    // raised the desktop host. Treat that as desktop interaction so a raised
    // host takes the concrete sibling-above-host placement path; a background
    // HWND_TOP is ignored and would leave widgets behind the host until the
    // user clicks Sillune. Overridden by the next real foreground change.
    static bool DesktopVisibleInFront(HWND host) {
        if (!host) return false;
        const HWND foreground = GetForegroundWindow();
        if (!foreground) return true;
        return IsDesktopForegroundWindow(foreground, host) ||
            IsShellSurfaceOfDesktop(foreground, host) || OwnDesktopInteraction(foreground);
    }
    static constexpr UINT_PTR SweepTimer = 1, SettleTimer = 2, DesktopTimer = 3, PolicyTimer = 4;
    static constexpr UINT PolicyMessage = WM_APP + 0x7d1;
    static void CALLBACK Location(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG, DWORD, DWORD) {
        if (current_ && !current_->policyPending_ && object == OBJID_WINDOW && window == GetForegroundWindow())
            current_->policyPending_=PostMessageW(current_->window_, PolicyMessage, 0, 0)!=FALSE;
    }
    // While the desktop is in front, Explorer raises it again without a new
    // foreground change: after Win+D's animation and on every click on the
    // desktop (any monitor). Widgets restack this often until it leaves.
    static constexpr UINT DesktopMs = 250;
    static constexpr UINT SweepMs = 2000, SettleMs = 300, SweepCount = 30;
    static DWORD ShellProcess() {
        DWORD pid = 0;
        if (const auto shell = GetShellWindow()) GetWindowThreadProcessId(shell, &pid);
        return pid;
    }
    void Hook() {
        if (hook_) { UnhookWinEvent(hook_); hook_ = nullptr; }
        hookProcess_ = ShellProcess();
        hook_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_REORDER, nullptr, Event, hookProcess_, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }
    // Startup and Explorer restarts: restack periodically for one minute in
    // case the desktop host appears without a visible top-level show event.
    void Sweep() {
        sweeps_ = 0;
        SetTimer(window_, SweepTimer, SweepMs, nullptr);
        RequestAll();
    }
    static void CALLBACK Event(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG child, DWORD, DWORD) {
        if (!current_ || object != OBJID_WINDOW || child != CHILDID_SELF || !window) return;
        if (GetAncestor(window, GA_PARENT) != GetDesktopWindow()) return;
        wchar_t name[16]{};
        if (!GetClassNameW(window, name, 16) || (wcscmp(name, L"WorkerW") && wcscmp(name, L"Progman"))) return;
        const HWND host = Host();
        // The sticky state also counts: Explorer can raise the host during a
        // foreground handoff (a closing menu, a null transition) when the live
        // foreground is not yet the desktop again. Waiting for the live check
        // would leave the raised host covering every component until the
        // periodic desktop timer runs.
        if ((host && foregroundDesktop == host) || IsDesktopInteractionForeground(GetForegroundWindow(), host)) {
            window_layer::Refresh();
            RequestAll(true);
        }
        SetTimer(current_->window_, SettleTimer, SettleMs, nullptr);
    }
    static void CALLBACK Foreground(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD) {
        if (current_) ForegroundChanged(window);
    }
public:
    // Called for every foreground change; public for tests.
    static void ForegroundChanged(HWND window) {
        window_layer::Refresh();
        // A null foreground is a transient handoff (for example while a popup
        // is being destroyed). It carries no evidence that the user left the
        // desktop; clearing the sticky state here would restack every desktop
        // component below a still-raised host. The handoff itself is a moment
        // when Explorer may raise the host, so repair the layer now instead of
        // waiting for the next foreground change or the desktop timer.
        if (!window) {
            if (foregroundDesktop) RequestAll(true);
            // Only during the startup sweeps: a mid-session null handoff says
            // nothing about where the user went (an application may be about to
            // take the foreground) and must not latch the desktop state.
            else if (current_ && current_->sweeps_ < SweepCount) {
                if (const HWND host = Host(); host && DesktopVisibleInFront(host)) {
                    foregroundDesktop = host;
                    RequestAll(true);
                }
            }
            return;
        }
        const bool wasDesktop = foregroundDesktop != nullptr;
        const HWND host = Host();
        foregroundDesktop = IsDesktopInteractionForeground(window, host) ? host : nullptr;
        if (foregroundDesktop) {
            if(IsDesktopForegroundWindow(window,host))selectedWidget = nullptr;
            RequestAll(true);
            if (current_) {
                SetTimer(current_->window_, SettleTimer, SettleMs, nullptr);
                SetTimer(current_->window_, DesktopTimer, DesktopMs, nullptr);
            }
            return;
        }
        if (current_) KillTimer(current_->window_, DesktopTimer);
        if (wasDesktop) RequestAll();
        if (!selectedWidget || !window) return;
        // The selected widget itself, its glass and its popups (menus, editors) keep it selected.
        for (HWND w = window; w; w = GetWindow(w, GW_OWNER)) {
            if (w == selectedWidget || InDesktopLayer(w)) return;
            const HWND owner = SurfaceOwner(w);
            if (owner && (owner == selectedWidget || IsDesktopWidget(owner))) return;
        }
        selectedWidget = nullptr;
        RequestAll();
    }
    // Called for every tick of the desktop timer with the live foreground
    // window; public for tests.
    static void DesktopTimerTick(HWND foreground) {
        // Between two windows there is briefly no foreground window at all. As
        // in ForegroundChanged(), that says nothing about where the user went.
        // Deciding now would end the desktop interaction just before the
        // taskbar or a menu receives the foreground, and neither restores it.
        if (!foreground) return;
        if (IsDesktopInteractionForeground(foreground, Host())) { RequestAll(); return; }
        // The foreground left the desktop without an event reaching us.
        foregroundDesktop = nullptr;
        if (current_) KillTimer(current_->window_, DesktopTimer);
        RequestAll();
    }
private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Watcher*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<Watcher*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(window, message, w, l);
        if (message == PolicyMessage || (message == WM_TIMER && w == PolicyTimer)) {
            self->policyPending_=false;
            window_layer::Refresh();
            if(self->slowPolicy_!=window_layer::balancedIdle) {
                self->slowPolicy_=window_layer::balancedIdle;
                SetTimer(window,PolicyTimer,self->slowPolicy_ ? 1500 : 250,nullptr);
            }
            return 0;
        }
        if (message == self->taskbarCreated_ && self->taskbarCreated_) {
            self->Hook(); self->Sweep(); return 0;
        }
        if (message == WM_TIMER && w == DesktopTimer) {
            DesktopTimerTick(GetForegroundWindow());
            return 0;
        }
        if (message == WM_TIMER && w == SettleTimer) {
            KillTimer(window, SettleTimer); RequestAll(); return 0;
        }
        if (message == WM_TIMER && w == SweepTimer) {
            if (!self->hookProcess_ && ShellProcess()) self->Hook();
            bool latched = false;
            if (const HWND host = Host(); host && DesktopVisibleInFront(host) && foregroundDesktop != host) {
                foregroundDesktop = host;
                latched = true;
            }
            RequestAll(latched);
            if (++self->sweeps_ >= SweepCount) KillTimer(window, SweepTimer);
            return 0;
        }
        return DefWindowProcW(window, message, w, l);
    }
    static inline Watcher* current_ = nullptr;
    HWND window_ = nullptr;
    HWINEVENTHOOK hook_ = nullptr, foregroundHook_ = nullptr, locationHook_ = nullptr;
    DWORD hookProcess_ = 0;
    UINT taskbarCreated_ = 0;
    unsigned sweeps_ = 0;
    bool policyPending_ = false, slowPolicy_ = false;
};
}  // namespace sillune::platform::windows::desktop_level
