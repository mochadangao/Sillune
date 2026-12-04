// The names and message numbers Sillune's windows and processes share must keep
// their values (older running processes and the installer rely on them) and
// the cross-window messages must not collide.
#include "platform/windows/sillune_window_ids.h"
#include "platform/windows/material/material_api.h"
#include "platform/windows/widget_ui/widget_snap_protocol.h"
#include <cstdlib>
#include <cwchar>
#include <iostream>

namespace ids = sillune::window_ids;
namespace snap = sillune::platform::windows::widget_snap;

constexpr UINT CrossWindow[] = {ids::TrayOpenMessage, ids::ShellWakeMessage, snap::Message, snap::CancelMessage,
                                SilluneMaterialStatusChangedMessage};
constexpr bool Distinct() {
    for (std::size_t i = 0; i < std::size(CrossWindow); ++i)
        for (std::size_t j = i + 1; j < std::size(CrossWindow); ++j)
            if (CrossWindow[i] == CrossWindow[j]) return false;
    return true;
}
static_assert(Distinct(), "cross-window messages must be distinct");
static_assert(ids::TrayOpenMessage == WM_APP + 42 && ids::ShellWakeMessage == WM_APP + 43, "values are a contract");

namespace {
int failures = 0;
void Check(bool ok, const char* what) { if (!ok) { std::cerr << "FAIL: " << what << '\n'; ++failures; } }
}

int main() {
    Check(!wcscmp(ids::DesktopWidgetProp, L"SilluneWidget"), "desktop widget property");
    Check(!wcscmp(ids::GlassOwnerProp, L"SilluneGlassOwner"), "glass owner property");
    Check(!wcscmp(ids::GlassSurfaceOwnerProp, L"SilluneGlassSurfaceOwner"), "glass surface owner property");
    Check(!wcscmp(ids::DockBarClass, L"SilluneNativeDesktopDockBar"), "Dock bar class (minimize hook finds it)");
    Check(!wcscmp(ids::TrayClass, L"SilluneNativeApplicationTray"), "tray class (installer finds it)");
    Check(!wcscmp(ids::ManagerClass, L"SilluneOriginalPageWindow"), "manager class (installer finds it)");
    Check(!wcscmp(ids::GlassSurfaceClass, L"SilluneSharedMaterialSurfaceV1"), "glass surface class");
    Check(ids::HasDesktopClassPrefix(ids::DockIconsClass) && ids::HasDesktopClassPrefix(ids::DockBarClass) &&
          ids::HasDesktopClassPrefix(L"SilluneNativeDesktopClock") && ids::HasDesktopClassPrefix(L"SilluneNativeDesktopWidget"),
          "desktop surfaces carry the prefix");
    Check(!ids::HasDesktopClassPrefix(ids::LaunchpadClass) && !ids::HasDesktopClassPrefix(L"SilluneNativeDesk") &&
          !ids::HasDesktopClassPrefix(nullptr), "other classes do not");
    if (!failures) std::cout << "window ids passed\n";
    return failures ? 1 : 0;
}
