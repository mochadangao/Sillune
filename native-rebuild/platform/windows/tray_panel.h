#pragma once
#include "core/ui/tray_menu.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace sillune::platform::windows {
// The panel's window class; the tray menu test finds the panel by this name.
inline constexpr wchar_t TrayPanelClass[] = L"SilluneTrayPanel";
// What the shell does when the tray's panel asks for it. Open, OpenDiagnostics,
// OpenWidgets, OpenTraySettings and Exit close the panel; the rest run while it
// stays open.
enum class TrayAction {
    Open, OpenDiagnostics, OpenWidgets, OpenTraySettings, Exit, Update, NextWallpaper,
    RandomWallpaper, ToggleBeautification, ToggleTaskbar, ToggleIcons, ToggleDock,
    ToggleIsland, ToggleOrganizer, ToggleMinimizeAnimation, ToggleDockAnimation
};
// The update row's state. Every other update status has no row at all.
enum class TrayPanelUpdate { None, Available, Downloading, Ready, Installing };
// Everything the panel draws. The shell reads it from its sessions on the UI
// thread; the panel itself keeps nothing but hover and keyboard focus.
struct TrayPanelState {
    // Version chip text, without the leading "v".
    std::wstring version;
    // The 桌面美化 master switch: on while any of its four modules runs.
    bool beautification = false;
    bool taskbar = false, icons = false, dock = false, island = false;
    bool organizer = false;
    // The two exit/minimize animation engines. Only one may run: the Dock's
    // Genie animation needs the Dock, and turning it on turns the standalone
    // macOS animation off (and the other way around).
    bool minimizeAnimation = false, dockAnimation = false;
    // Which items the user left visible in the settings page. Exit and the
    // custom-menu row are fixed and have no bit here.
    std::uint32_t visibleItems = ui::TrayMenuItemsAll;
    TrayPanelUpdate update = TrayPanelUpdate::None;
    std::wstring updateVersion;
    int updateProgress = 0;
};
// Modal, like the widget menus. `read` supplies the model and is read again
// after every command and on a short timer, so a download that starts or ends
// while the panel is open updates its row. `apply` runs a command that keeps
// the panel open; the command that closes it is returned.
std::optional<TrayAction> ShowTrayPanel(HWND owner, POINT position,
                                        std::function<TrayPanelState()> read,
                                        std::function<void(TrayAction)> apply);
}
