#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

// The tray panel's configurable items. The string ids are stored in the
// preferences file, so they must stay stable; append new items before Count.
namespace sillune::ui {
enum class TrayMenuItem : unsigned {
    Beautification, Taskbar, Icons, Dock, Island, Organizer, Widgets,
    NextWallpaper, RandomWallpaper, Open, OpenDiagnostics,
    MinimizeAnimation, DockGenieAnimation, Count
};
inline constexpr unsigned TrayMenuItemCount = static_cast<unsigned>(TrayMenuItem::Count);
inline constexpr std::array<std::string_view, TrayMenuItemCount> TrayMenuItemIds{
    "beautification", "taskbar", "icons", "dock", "island", "organizer", "widgets",
    "nextWallpaper", "randomWallpaper", "open", "diagnostics",
    "minimizeAnimation", "dockGenieAnimation"};
inline constexpr std::uint32_t TrayMenuItemBit(TrayMenuItem item) {
    return 1u << static_cast<unsigned>(item);
}
inline constexpr std::uint32_t TrayMenuItemsAll = (1u << TrayMenuItemCount) - 1;
inline std::optional<TrayMenuItem> ParseTrayMenuItem(std::string_view id) {
    for (unsigned index = 0; index < TrayMenuItemCount; ++index) {
        if (TrayMenuItemIds[index] == id) return static_cast<TrayMenuItem>(index);
    }
    return std::nullopt;
}
}
