#include "core/wallpaper/wallpaper_types.h"
#include "platform/windows/wallpaper/web_wallpaper_url.h"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {
using sillune::platform::windows::WebWallpaperFilePath;
using sillune::platform::windows::WebWallpaperFileUrl;
using sillune::platform::windows::WebWallpaperNavigationAllowed;
namespace wallpaper = sillune::wallpaper;

void Expect(bool value, const char* reason) {
    if (!value) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}
void EncodingAndRoundTrip() {
    const auto url = WebWallpaperFileUrl(L"C:\\Users\\A B\\壁纸\\index.html");
    Expect(url.has_value(), "an absolute page path produces a file URL");
    Expect(*url == L"file:///C:/Users/A%20B/%E5%A3%81%E7%BA%B8/index.html",
        "spaces and non-ASCII names are percent-encoded");
    const auto path = WebWallpaperFilePath(*url);
    Expect(path.has_value() && *path == L"C:\\Users\\A B\\壁纸\\index.html",
        "a file URL round-trips to the original path");
    const auto hashed = WebWallpaperFilePath(L"file:///C:/root/page/a%23b.html");
    Expect(hashed.has_value() && *hashed == L"C:\\root\\page\\a#b.html",
        "a percent-encoded hash stays part of the file name");
    Expect(WebWallpaperFilePath(L"file:///C:/root/page/index.html?magpie=1") ==
        std::optional<std::wstring>(L"C:\\root\\page\\index.html"),
        "the query is not part of the local path");
    Expect(WebWallpaperFilePath(L"file:///C:/root/page/index.html#section") ==
        std::optional<std::wstring>(L"C:\\root\\page\\index.html"),
        "the fragment is not part of the local path");
    Expect(!WebWallpaperFileUrl(L"relative\\index.html"), "a relative path is rejected");
    Expect(!WebWallpaperFileUrl(L"C:relative\\index.html"), "a drive-relative path is rejected");
    Expect(!WebWallpaperFileUrl(L"\\\\server\\share\\index.html"), "a UNC path is rejected");
    Expect(!WebWallpaperFileUrl(L"C:\\root\\page\\stream:index.html"),
        "an NTFS stream path is rejected");
    Expect(!WebWallpaperFilePath(L"http://127.0.0.1:17425/index.html"),
        "an HTTP URI is not a local path");
    Expect(!WebWallpaperFilePath(L"file:///C:relative/index.html"),
        "a drive-relative file URI is not a local page");
    Expect(!WebWallpaperFilePath(L"file:///C:/root/page/%00index.html"),
        "an encoded NUL cannot truncate the navigation path");
}
void NavigationBoundary() {
    const std::wstring directory = L"C:\\library\\media\\custom-1";
    Expect(WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-1/index.html", directory),
        "the imported page is allowed");
    Expect(WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-1/index.html?magpie=1", directory),
        "the wallpaper query is allowed");
    Expect(WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-1/index.html#section", directory),
        "a same-document fragment is allowed");
    Expect(WebWallpaperNavigationAllowed(L"FILE:///c:/library/media/custom-1/assets/page.html", directory),
        "the scheme and path compare case-insensitively");
    Expect(WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-1/folder%20name/page.html", directory),
        "an encoded subfolder of the imported tree is allowed");
    Expect(WebWallpaperNavigationAllowed(L"about:blank", directory), "about:blank is allowed");
    Expect(!WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-10/index.html", directory),
        "a sibling folder with a shared prefix is not inside the entry folder");
    Expect(!WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-1", directory),
        "the folder itself is not a page");
    Expect(!WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-1/../secret.html", directory),
        "traversal out of the entry folder is rejected");
    Expect(!WebWallpaperNavigationAllowed(L"file:///C:/library/media/custom-1/%2e%2e/secret.html", directory),
        "percent-encoded traversal is rejected after decoding");
    Expect(!WebWallpaperNavigationAllowed(L"file:///C:/library/other/index.html", directory),
        "another imported wallpaper is not reachable by navigation");
    Expect(!WebWallpaperNavigationAllowed(L"http://127.0.0.1:17425/", directory),
        "a top-level HTTP navigation is rejected");
    Expect(!WebWallpaperNavigationAllowed(L"https://example.com/", directory),
        "a remote page is rejected");
    Expect(!WebWallpaperNavigationAllowed(L"data:text/html,<b>x</b>", directory),
        "a data document is rejected");
    Expect(!WebWallpaperNavigationAllowed(L"file://server/share/index.html", directory),
        "a UNC file URL is rejected");
    Expect(!WebWallpaperNavigationAllowed(L"", directory), "an empty URI is rejected");
}
void ConcurrencyCap() {
    const std::vector<std::uint64_t> none;
    Expect(wallpaper::CanActivateWebDisplay(none, 1), "the first web display may start");
    const std::vector<std::uint64_t> one{1};
    Expect(wallpaper::CanActivateWebDisplay(one, 2), "the second web display may start");
    const std::vector<std::uint64_t> two{1, 2};
    Expect(!wallpaper::CanActivateWebDisplay(two, 3), "a third web display is refused");
    Expect(wallpaper::CanActivateWebDisplay(two, 2),
        "switching pages on a display that already runs web reuses its slot");
}
}
int main() {
    EncodingAndRoundTrip();
    NavigationBoundary();
    ConcurrencyCap();
    std::cout << "wallpaper web URL tests passed\n";
}
