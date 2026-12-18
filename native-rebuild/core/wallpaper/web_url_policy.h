#pragma once

#include <cstddef>
#include <string>

namespace sillune::wallpaper {

// URL web wallpapers are hosted pages referenced by an http(s) address
// instead of a copied local folder. The same policy gates the management page,
// the library manifest and the WebView2 navigation handler so all three agree.
inline constexpr std::size_t kMaxWebWallpaperUrlLength = 2048;

// True only for an absolute http:// or https:// URL made of printable ASCII
// without credentials, backslashes, whitespace or control characters.
bool IsValidWebWallpaperUrl(const std::string& url) noexcept;

// Canonical lower-case scheme://host[:port] with default ports omitted and the
// host lower-cased. Empty when the URL is rejected.
std::string WebWallpaperUrlOrigin(const std::string& url) noexcept;

// Allows about:blank, the entry origin itself, and an http->https upgrade of
// the same host and explicit port. Any other navigation or frame document is
// rejected so a remote page cannot leave its origin.
bool WebWallpaperUrlNavigationAllowed(const std::string& targetUrl,
    const std::string& entryOrigin) noexcept;

// Human-readable default title derived from the URL (host[:port] + path),
// truncated to the library title limit. Empty for an invalid URL.
std::string WebWallpaperUrlTitle(const std::string& url) noexcept;

} // namespace sillune::wallpaper
