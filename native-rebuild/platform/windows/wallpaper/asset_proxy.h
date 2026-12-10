#pragma once

#include <memory>
#include <string>

namespace sillune::platform::windows {

/**
 * Loopback relay for display-only wallpaper assets (thumbnails, hero images and
 * undownloaded video previews).
 *
 * The manager page runs on https://sillune.localhost and cannot load an HTTP
 * intranet origin because WebView2 rejects mixed content. This proxy listens on
 * an ephemeral 127.0.0.1 port and forwards only paths below the configured
 * repository base to that same origin, so the page always sees a trusted
 * loopback URL while native downloads keep using the intranet address directly.
 *
 * Created and stopped on the UI thread. Requests are served on worker threads.
 */
class WallpaperAssetProxy final {
public:
    explicit WallpaperAssetProxy(std::string sourceBase);
    ~WallpaperAssetProxy();
    WallpaperAssetProxy(const WallpaperAssetProxy&) = delete;
    WallpaperAssetProxy& operator=(const WallpaperAssetProxy&) = delete;

    /** Starts the loopback listener. Returns false when the base is invalid or
     *  the port cannot be opened; display URLs then keep the remote origin. */
    bool Start() noexcept;
    void Stop() noexcept;
    bool Started() const noexcept;

    /** Rewrites an absolute URL on the configured origin to the loopback proxy.
     *  Returns the input unchanged when the URL is outside that origin or the
     *  proxy is not running. */
    std::string Map(const std::string& remoteUrl) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sillune::platform::windows
