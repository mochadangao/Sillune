#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace sillune::ui {
enum class ApplicationSettingsAction {
    Snapshot, Language, UiTheme, BalancedMode, Autostart, CheckUpdate, DownloadUpdate, InstallUpdate,
    ChooseWallpaperDirectory, SetWallpaperDirectory, ChooseDataDirectory, RestartApplication,
    InterfaceScale, PreviewInterfaceScale, ChooseGame, RemoveGame, TrayItem, ResetTrayItems,
    WallpaperSource
};
struct ApplicationSettingsPageCommand {
    ApplicationSettingsAction action = ApplicationSettingsAction::Snapshot;
    std::string language{};
    bool flag = false;
    // Only set by the host for SetWallpaperDirectory; never parsed from the page.
    std::string directory{};
    // Repository root typed in Settings (empty restores the CDN).
    std::string source{};
    int scalePercent = 75;
    unsigned gameIndex = 0;
    std::string uiTheme{};
    // The tray item whose visibility the page toggled.
    std::string trayItemId{};
};
std::optional<ApplicationSettingsPageCommand> ParseApplicationSettingsPageJson(
    std::wstring_view json) noexcept;
}
