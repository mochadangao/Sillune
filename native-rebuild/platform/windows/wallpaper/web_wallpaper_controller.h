#pragma once

#include "core/wallpaper/wallpaper_types.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sillune::platform::windows {

// Hosts imported local HTML folders on the desktop wallpaper layer. Every
// display owns a host window and a WebView2 controller; all of them share one
// browser environment so switching wallpapers does not start a browser again.
//
// All methods belong to one actor thread, which must run a message loop through
// Pump(). The object must be destroyed on that thread, like the mpv controller.
class WebWallpaperController final : public sillune::wallpaper::IWebWallpaperController {
public:
    // A verification parent redirects every host window into that window (used
    // by diagnostics and tests) instead of the live Progman/WorkerW layer.
    explicit WebWallpaperController(HWND verificationParent = nullptr);
    ~WebWallpaperController() override;
    WebWallpaperController(const WebWallpaperController&) = delete;
    WebWallpaperController& operator=(const WebWallpaperController&) = delete;

    bool Start(std::uint64_t displayId, const std::string& entryPath) override;
    bool Command(std::uint64_t displayId, sillune::wallpaper::MpvCommand command) override;
    bool Navigate(std::uint64_t displayId, const std::string& entryPath) override;
    void Stop(std::uint64_t displayId) override;
    bool Recover(std::uint64_t displayId) override;
    bool SavePreview(std::uint64_t displayId, const std::wstring& path) override;
    void Pump() override;

    bool IsActive(std::uint64_t displayId) const;
    bool Failed(std::uint64_t displayId) const override;
    std::vector<std::uint64_t> ActiveDisplays() const;
    // Private (commit) bytes of the shared browser process while the display is
    // active; 0 when none runs. Every active display reports the same value.
    std::uint64_t PrivateBytes(std::uint64_t displayId) const;
    // The shared browser process. Creation time defeats PID reuse.
    std::optional<std::pair<std::uint32_t, std::uint64_t>> BrowserIdentity() const;
    std::string LastError() const;
    // Bounded actor-thread wait for the current page's first load. Used by
    // startup diagnostics and tests; false when loading failed or timed out.
    bool WaitForLoad(std::uint64_t displayId, unsigned timeoutMilliseconds = 10000);

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace sillune::platform::windows
