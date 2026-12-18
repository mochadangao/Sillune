#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sillune::wallpaper {

enum class MpvCommand { Pause, Resume };
enum class WallpaperState { Stopped, Playing, Paused, Failed };

// Every active web view keeps its own browser controller even though the
// browser process is shared. Cap how many displays may run web wallpapers at
// once; switching pages on a display that already runs web reuses its slot.
inline constexpr std::size_t kMaxActiveWebDisplays = 2;
inline bool CanActivateWebDisplay(const std::vector<std::uint64_t>& activeDisplays,
                                  std::uint64_t displayId) {
    if (std::find(activeDisplays.begin(), activeDisplays.end(), displayId) != activeDisplays.end())
        return true;
    return activeDisplays.size() < kMaxActiveWebDisplays;
}

struct DisplayWallpaper {
    std::uint64_t displayId = 0;
    std::string mediaPath;
    WallpaperState state = WallpaperState::Stopped;
};

class IMpvController {
public:
    virtual ~IMpvController() = default;
    virtual bool Start(std::uint64_t displayId, const std::string& mediaPath) = 0;
    virtual bool Command(std::uint64_t displayId, MpvCommand command) = 0;
    virtual void Stop(std::uint64_t displayId) = 0;
    virtual bool Recover(std::uint64_t displayId) = 0;
};

// Hosts a local HTML folder or a remote http(s) page on the desktop layer.
// `entryPath` is either the absolute path of the imported index.html or a
// validated http(s) URL. Implementations own one browser controller per display
// but share one browser environment process-wide.
class IWebWallpaperController {
public:
    virtual ~IWebWallpaperController() = default;
    virtual bool Start(std::uint64_t displayId, const std::string& entryPath) = 0;
    virtual bool Command(std::uint64_t displayId, MpvCommand command) = 0;
    virtual bool Navigate(std::uint64_t displayId, const std::string& entryPath) = 0;
    virtual void Stop(std::uint64_t displayId) = 0;
    virtual bool Recover(std::uint64_t displayId) = 0;
    // Writes a still of the current page (JPEG) for the Windows wallpaper,
    // which is what the desktop glass samples behind widgets. Returns false
    // while the page has not painted or is paused; the caller retries.
    virtual bool SavePreview(std::uint64_t displayId, const std::wstring& path) = 0;
    // True after the current navigation completed with an error. The caller
    // must not keep reporting a blank page as playing.
    virtual bool Failed(std::uint64_t displayId) const = 0;
    // Runs this thread's window messages; WebView2 delivers every asynchronous
    // completion through the message loop, so the owner must call it while the
    // controller is active.
    virtual void Pump() = 0;
};

}  // namespace sillune::wallpaper
