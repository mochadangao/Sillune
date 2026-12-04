#pragma once
#include "core/ui/page_bridge.h"
#include "core/ui/wallpaper_page_protocol.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace sillune::platform::windows {
// Owns only the presentation window and WebView lifetime. Business state stays in Shell.
class WebViewPageWindow final {
public:
    using CommandHandler = std::function<std::wstring(ui::PageCommand)>;
    using WallpaperHandler = std::function<void(const ui::WallpaperPageCommand&)>;
    using WallpaperDropHandler = std::function<void(std::vector<std::wstring>)>;
    using MusicDropHandler = std::function<void(std::vector<std::wstring>)>;
    using ApplicationCommandHandler = std::function<void(std::wstring_view)>;
    using VisibilityHandler = std::function<void(bool)>;
    using LingerHandler = std::function<void(bool)>;
    // UI-thread, non-reentrant manifest lookup: exact filename -> expected bytes.
    // Zero, missing callback or exception denies access. Never return a file path.
    using MusicFontAssetLookup = std::function<std::uint64_t(std::wstring_view)>;
    // The composition root owns the exact domain parsers. This window only
    // validates the page origin, bounds the envelope, and defers delivery.
    void ConfigureApplicationCommands(ApplicationCommandHandler handler);
    void ConfigureVisibility(VisibilityHandler handler);
    // A window the user closes stays hidden for this long before it is really
    // destroyed, so reopening it within that time is immediate and starts no
    // new browser. Zero (the default) destroys at once. The handler runs on
    // the UI thread with true when lingering begins and false when the window
    // is shown again; a window destroyed when the time is up ends Run as usual.
    void ConfigureLinger(LingerHandler handler, unsigned milliseconds);
    // True while the window is closed for the user but still alive.
    bool Lingering() const;
    // UI thread; callable before Run. From then on every Run shows a plain
    // panel at the window's bounds at once, until the first page is ready and
    // the window itself appears. Its colours follow the page theme, its text
    // the language. Off by default: the window alone, hidden until ready.
    void EnableLoadingSurface(bool lightTheme, bool english);
    // Starts the UI file check on a worker so the first Run finds it done.
    // Any thread; returns at once and never fails the caller.
    static void PrewarmUiCheck();
    void ConfigureThreadWake(UINT message, std::function<void()> handler);
    // UI thread; callable before Run. Resizes around the current top-left.
    bool SetInterfaceScale(int percent);
    void ConfigureWallpaper(WallpaperHandler handler,std::wstring mediaDirectory,
        WallpaperDropHandler dropHandler = {});
    void ConfigureMusicBackground(std::wstring mediaDirectory);
    void ConfigureMusicFonts(std::wstring fontDirectory, MusicFontAssetLookup lookup = {});
    void ConfigureMusicDrop(MusicDropHandler handler);
    int Run(HINSTANCE instance, CommandHandler handler, bool verification = false,
        const std::wstring& verificationReadyScript = {},unsigned verificationRasterDpi = 0);
    // The host's own close: destroys the window, never lingers.
    void RequestClose();
    void SetGameCovered(bool covered);
    void Post(const std::wstring& message);
    void Present();
    HWND Handle() const;
private:
    struct State;
    std::shared_ptr<State> state_;
    WallpaperHandler wallpaperHandler_;
    WallpaperDropHandler wallpaperDropHandler_;
    MusicDropHandler musicDropHandler_;
    std::wstring wallpaperMediaDirectory_;
    std::wstring musicBackgroundMediaDirectory_;
    std::wstring musicFontDirectory_;
    MusicFontAssetLookup musicFontAssetLookup_;
    ApplicationCommandHandler applicationHandler_;
    VisibilityHandler visibilityHandler_;
    LingerHandler lingerHandler_;
    unsigned lingerMilliseconds_ = 0;
    bool loadingSurfaceEnabled_ = false, loadingLightTheme_ = false, loadingEnglish_ = false;
    UINT wakeMessage_ = 0;
    int interfaceScale_ = 75;
    std::function<void()> wakeHandler_;
    static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM);
};
}
