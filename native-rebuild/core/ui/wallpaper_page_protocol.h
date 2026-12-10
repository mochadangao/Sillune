#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sillune::ui {
enum class WallpaperAction {
    Snapshot, Refresh, Import, StopAll, Download, Cancel, Remove, Apply,
    Pause, Resume, Stop, Fit, Volume, PauseFullscreen, Preview, EndPreview, Like, ApplyAll, Stats, EndStats,
    RefreshVideos,
    // Appended last so existing numerics stay stable for objects that are
    // compiled against an older copy of this header.
    ImportWeb
};
struct WallpaperPageCommand {
    WallpaperAction action = WallpaperAction::Snapshot;
    std::string id;
    std::uint64_t display = 0;
    int volume = 0;
    bool flag = false;
};
bool ValidWallpaperId(std::string_view id) noexcept;
std::optional<WallpaperPageCommand> ParseWallpaperPageJson(std::wstring_view json) noexcept;
}
