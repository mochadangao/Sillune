#pragma once
#include <windows.h>
#include <cwchar>

// Names Sillune's windows use to recognise each other: window properties and
// class names that more than one file (or process: the material DLL, the
// minimize hook, the installer's shutdown helper) depends on. Changing a
// value here changes it for every user at once; within a build the values are
// a contract, so do not rename them piecemeal. The values were renamed with
// the product, so the installer shutdown helper also matches the pre-rename
// "Lume..." class names to close an old shell before upgrading (see
// installer_shutdown.cpp).
// Classes used only inside one file stay private to that file.
namespace sillune::window_ids {

// Window properties.
// A desktop widget: takes part in desktop-level stacking and snapping.
inline constexpr wchar_t DesktopWidgetProp[] = L"SilluneWidget";
// A desktop widget that always stays at the bottom of that layer, under the
// Dock and every other widget, and is never raised by a click.
inline constexpr wchar_t DesktopBottomProp[] = L"SilluneBottom";
// A desktop widget that holds desktop icons (the icon organizer): it stays
// above every ordinary widget and below the Dock, whatever was clicked last.
inline constexpr wchar_t DesktopShelfProp[] = L"SilluneShelf";
// A Sillune window that takes dropped files (the island's file tray, the 时光
// widget): an icon dragged out of the organizer is handed to it as a file,
// as to another program, instead of being kept back as over the desktop.
inline constexpr wchar_t FileDropProp[] = L"SilluneFileDrop";
// On a click-through display window: the desktop widget it draws for. It
// shares that widget's place in the desktop layer, directly below it.
inline constexpr wchar_t DesktopCompanionOwnerProp[] = L"SilluneCompanionOwner";
// A window that owns a glass material instance.
inline constexpr wchar_t GlassOwnerProp[] = L"SilluneGlassOwner";
// On a glass surface window: the HWND it renders glass for.
inline constexpr wchar_t GlassSurfaceOwnerProp[] = L"SilluneGlassSurfaceOwner";
// Coalesces UI requests while the material's own thread is busy rendering.
inline constexpr wchar_t GlassRestackPendingProp[] = L"SilluneGlassRestackPending";
// Runtime-only display policy; never changes the persisted enabled preference.
inline constexpr wchar_t LayerSuppressedProp[] = L"SilluneLayerSuppressed";
inline constexpr wchar_t LayerRoleProp[] = L"SilluneLayerRole";
// An editor opened over the desktop layer (the settings panel): after a
// restack it rejoins the top of the layer, under every application window.
inline constexpr wchar_t LayerAboveProp[] = L"SilluneLayerAbove";
// Fully covered desktop content; independent of layer suppression/visibility.
inline constexpr wchar_t ContentOccludedProp[] = L"SilluneContentOccluded";

// Class names.
// Every native desktop surface (Dock, clock, calendar, widgets) starts with this.
inline constexpr wchar_t DesktopClassPrefix[] = L"SilluneNativeDesktop";
inline constexpr wchar_t AnimationOwnerProperty[] = L"Sillune.MinimizeAnimation.Active.v1";
inline constexpr wchar_t DockIconsClass[] = L"SilluneNativeDesktopDock";
inline constexpr wchar_t DockBarClass[] = L"SilluneNativeDesktopDockBar";
inline constexpr wchar_t LaunchpadClass[] = L"SilluneDockLaunchpad";
inline constexpr wchar_t CollectionPopupClass[] = L"SilluneDockCollectionPopup";
inline constexpr wchar_t WidgetMenuClass[] = L"SilluneWidgetMenuWindow";
inline constexpr wchar_t ManagerClass[] = L"SilluneOriginalPageWindow";
inline constexpr wchar_t TrayClass[] = L"SilluneNativeApplicationTray";
inline constexpr wchar_t GlassSurfaceClass[] = L"SilluneSharedMaterialSurfaceV1";

// Private messages that cross a window or process boundary. A receiver must
// never reuse one of these numbers for its own private message. Values are
// unchanged from before they were collected here.
// Posted by a second SilluneShell to the running tray window: open the manager.
inline constexpr UINT TrayOpenMessage = WM_APP + 42;
// Posted to the shell's UI thread (no window): drain queued music work.
inline constexpr UINT ShellWakeMessage = WM_APP + 43;
// Ask a material worker to recheck its current owner and desktop companions.
inline constexpr UINT GlassRestackMessage = WM_APP + 1;
// Also cross-window, defined beside their protocols and checked below:
// widget_snap::Message/CancelMessage (WM_APP+0x6a4/0x6a5, sent between
// desktop widgets) and SilluneMaterialStatusChangedMessage (WM_APP+0x5a0, posted
// by SilluneGlass.dll to the window owning the glass).

inline bool HasDesktopClassPrefix(const wchar_t* name) {
    return name && wcsncmp(name, DesktopClassPrefix, sizeof(DesktopClassPrefix) / sizeof(wchar_t) - 1) == 0;
}
inline bool IsClass(HWND window, const wchar_t* name) {
    wchar_t actual[64]{};
    return GetClassNameW(window, actual, 64) && wcscmp(actual, name) == 0;
}

}  // namespace sillune::window_ids
