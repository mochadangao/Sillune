#include "core/wallpaper/web_url_policy.h"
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
void UrlPolicy() {
    Expect(wallpaper::IsValidWebWallpaperUrl("https://example.com"),
        "a plain https URL is a valid web wallpaper");
    Expect(wallpaper::IsValidWebWallpaperUrl("http://Example.COM:8080/wall.html?x=1#frag"),
        "http, explicit port, path, query and fragment are accepted");
    Expect(wallpaper::IsValidWebWallpaperUrl("https://[2001:DB8::1]:8443/watch"),
        "an IPv6 literal with a port is accepted");
    Expect(wallpaper::IsValidWebWallpaperUrl("https://example.com:443/"),
        "a default https port is accepted");
    const std::string prefix = "https://example.com/";
    const std::string longest = prefix + std::string(2048 - prefix.size(), 'a');
    Expect(wallpaper::IsValidWebWallpaperUrl(longest), "a 2048-char URL is accepted");
    Expect(!wallpaper::IsValidWebWallpaperUrl(longest + "a"), "a URL over 2048 chars is rejected");
    for (const auto* url : {
             "", "ftp://example.com", "file:///C:/index.html", "javascript:alert(1)",
             "data:text/html,x", "about:blank", "http://", "http:///path",
             "http://user:pass@example.com", "http://@example.com",
             "https://example.com/a b", "https://example.com/\n",
             "https://example.com\\evil", "https://exa\u00e9mple.com",
             "http://example.com:0", "http://example.com:65536", "http://example.com:",
             "http://[bad]", "http://a..b", "http://.example.com", "http://example.com.",
             "https://example.com:8080:90/"}) {
        Expect(!wallpaper::IsValidWebWallpaperUrl(url), "reject an invalid web wallpaper URL");
    }
    Expect(wallpaper::WebWallpaperUrlOrigin("HTTPS://Example.COM:443/Path") == "https://example.com",
        "origin lower-cases the host and drops the default https port");
    Expect(wallpaper::WebWallpaperUrlOrigin("http://Example.com:80/a") == "http://example.com",
        "origin drops the default http port");
    Expect(wallpaper::WebWallpaperUrlOrigin("http://example.com:8080/a") == "http://example.com:8080",
        "origin keeps a non-default port");
    Expect(wallpaper::WebWallpaperUrlOrigin("https://[2001:DB8::1]:8443/x") ==
        "https://[2001:db8::1]:8443", "origin canonicalizes an IPv6 literal");
    Expect(wallpaper::WebWallpaperUrlOrigin("javascript:alert(1)").empty(),
        "an invalid URL has no origin");
    Expect(wallpaper::WebWallpaperUrlTitle("https://example.com/") == "example.com",
        "a root URL title is its host");
    Expect(wallpaper::WebWallpaperUrlTitle("https://example.com/watch?x=1") == "example.com/watch",
        "a title keeps the path but not the query");
    Expect(wallpaper::WebWallpaperUrlTitle("http://example.com:8080/demo") == "example.com:8080/demo",
        "a title keeps an explicit port");
    Expect(wallpaper::WebWallpaperUrlTitle("ftp://example.com").empty(),
        "an invalid URL has no title");
    const std::string longPath = "https://example.com/" + std::string(600, 'a');
    Expect(wallpaper::WebWallpaperUrlTitle(longPath).size() == 512,
        "a derived title is truncated to the library title limit");

    const auto origin = wallpaper::WebWallpaperUrlOrigin("https://example.com/watch");
    Expect(wallpaper::WebWallpaperUrlNavigationAllowed("https://example.com/other", origin),
        "same-origin navigation is allowed");
    Expect(wallpaper::WebWallpaperUrlNavigationAllowed("about:blank", origin),
        "about:blank is allowed");
    Expect(wallpaper::WebWallpaperUrlNavigationAllowed("ABOUT:BLANK", origin),
        "about:blank comparison is case-insensitive");
    Expect(!wallpaper::WebWallpaperUrlNavigationAllowed("http://example.com/", origin),
        "an https page cannot downgrade to http");
    Expect(!wallpaper::WebWallpaperUrlNavigationAllowed("https://other.example/", origin),
        "cross-origin navigation is rejected");
    Expect(!wallpaper::WebWallpaperUrlNavigationAllowed("https://example.com.evil.test/", origin),
        "a prefix-similar host is rejected");
    Expect(!wallpaper::WebWallpaperUrlNavigationAllowed("javascript:alert(1)", origin),
        "script URLs are rejected");
    Expect(!wallpaper::WebWallpaperUrlNavigationAllowed("", origin),
        "empty navigation is rejected");
    const auto httpOrigin = wallpaper::WebWallpaperUrlOrigin("http://example.com/");
    Expect(wallpaper::WebWallpaperUrlNavigationAllowed("https://example.com/secure", httpOrigin),
        "an http page may upgrade to the same https origin");
    const auto httpPortOrigin = wallpaper::WebWallpaperUrlOrigin("http://example.com:8080/");
    Expect(wallpaper::WebWallpaperUrlNavigationAllowed("https://example.com:8080/x", httpPortOrigin),
        "an upgrade keeps the same explicit port");
    Expect(!wallpaper::WebWallpaperUrlNavigationAllowed("https://example.com/x", httpPortOrigin),
        "an upgrade cannot change the explicit port");
    Expect(!wallpaper::WebWallpaperUrlNavigationAllowed("https://example.com/", "not a url"),
        "an invalid entry origin allows nothing");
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
    UrlPolicy();
    ConcurrencyCap();
    std::cout << "wallpaper web URL tests passed\n";
}
