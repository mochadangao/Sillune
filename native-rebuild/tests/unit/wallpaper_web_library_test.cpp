#include "core/wallpaper/catalog.h"
#include "core/wallpaper/library.h"
#include "vendor/nlohmann/json.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {
using namespace sillune::wallpaper;
namespace fs = std::filesystem;
using Json = nlohmann::json;

void Expect(bool value, const char* reason) {
    if (!value) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}
void WriteText(const fs::path& path, const std::string& value) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << value;
    Expect(bool(output), "write fixture file");
}
std::string ReadText(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
std::uint64_t MediaEntries(const fs::path& root) {
    std::error_code error;
    std::uint64_t count = 0;
    for (fs::directory_iterator it(root / "media", error), end; it != end; it.increment(error)) {
        if (error) break;
        ++count;
    }
    return count;
}
void MakePage(const fs::path& source, const char* indexName = "index.html") {
    WriteText(source / indexName, "<!doctype html><title>fixture</title><canvas></canvas>");
    WriteText(source / "assets" / "page.css", "html,body{margin:0}");
    WriteText(source / "assets" / "page.js", "document.title='fixture';");
}
void ImportRoundTrip(const fs::path& base) {
    const auto root = base / "round-trip";
    const auto source = base / "我的网页壁纸";
    MakePage(source);
    Library library(root.u8string());
    Expect(library.Load().ok && library.Items().empty(), "empty library is valid before web import");
    const auto imported = library.ImportWeb(source.u8string());
    Expect(imported.ok && !imported.id.empty(), "import a folder that contains index.html");
    Expect(fs::is_regular_file(imported.path), "the resolved entry is the page itself");
    Expect(imported.path.size() > 11 && imported.path.substr(imported.path.size() - 10) == "index.html",
        "the entry point is index.html");
    Expect(fs::exists(source), "import preserves the source folder");
    const auto entry = library.Find(imported.id);
    Expect(entry && entry->imported && !entry->protectedMedia && entry->item.kind == MediaKind::Web,
        "web entries are local and unprotected");
    Expect(entry->item.sizeBytes > 0, "web entries carry the copied tree size");
    const auto playable = library.ResolvePlayablePath(imported.id);
    Expect(playable.ok && playable.path == imported.path, "a web entry resolves its owned page");
    const auto manifest = ReadText(root / "library.json");
    Expect(manifest.find("\"kind\": \"web\"") != std::string::npos ||
        manifest.find("\"kind\":\"web\"") != std::string::npos, "kind serializes as web");
    Expect(manifest.find(entry->item.id + "/index.html") != std::string::npos,
        "the manifest stores the folder-relative page path");
    Library reopened(root.u8string());
    Expect(reopened.Load().ok && reopened.Items().size() == 1,
        "a web entry survives a library reload");
    Expect(reopened.Items().front().item.kind == MediaKind::Web &&
        reopened.ResolvePlayablePath(imported.id).ok, "reloaded web metadata stays playable");
    const auto removed = reopened.Remove(imported.id);
    Expect(removed.ok, "remove a web entry");
    Expect(!fs::exists(fs::u8path(imported.path).parent_path()), "remove deletes the copied folder");
    Expect(fs::exists(source), "remove never deletes the source folder");
    Library finalLoad(root.u8string());
    Expect(finalLoad.Load().ok && finalLoad.Items().empty(), "removal persists");
}
void UppercaseIndex(const fs::path& base) {
    const auto root = base / "uppercase-index";
    const auto source = base / "uppercase-page";
    MakePage(source, "INDEX.HTML");
    Library library(root.u8string());
    const auto imported = library.ImportWeb(source.u8string());
    Expect(imported.ok, "index.html is recognised case-insensitively");
    Expect(fs::u8path(imported.path).filename().u8string() == "INDEX.HTML",
        "the entry keeps the source file name");
    Library reopened(root.u8string());
    Expect(reopened.Load().ok && reopened.ResolvePlayablePath(imported.id).ok,
        "a differently-cased entry point reloads");
    Expect(reopened.Remove(imported.id).ok, "remove a web entry with a differently-cased page");
}
void MissingIndexIsRejected(const fs::path& base) {
    const auto root = base / "missing-index";
    const auto source = base / "no-index";
    WriteText(source / "page.html", "<!doctype html>");
    Library library(root.u8string());
    const auto imported = library.ImportWeb(source.u8string());
    Expect(!imported.ok && imported.error == "WALLPAPER_IMPORT_INDEX",
        "a folder without index.html is rejected with an explicit code");
    Expect(library.Items().empty() && MediaEntries(root) == 0,
        "a rejected web import leaves no half-copied folder");
    Expect(!library.ImportWeb((source / "page.html").u8string()).ok,
        "a regular file is not a web wallpaper folder");
}
void PathShapeIsValidated(const fs::path& base) {
    const auto root = base / "path-shape";
    const auto source = base / "shape-page";
    MakePage(source);
    Library library(root.u8string());
    const auto imported = library.ImportWeb(source.u8string());
    Expect(imported.ok, "prepare a valid web entry");
    const auto manifestPath = root / "library.json";
    const auto original = Json::parse(ReadText(manifestPath));
    const auto id = imported.id;
    for (const auto& file : {
             std::string("../" + id + "/index.html"),
             std::string(id + "/page.html"),
             std::string("index.html"),
             std::string(id + "\\index.html"),
             std::string(id + "/../index.html")}) {
        auto damaged = original;
        damaged["items"][0]["file"] = file;
        WriteText(manifestPath, damaged.dump());
        Library rejected(root.u8string());
        Expect(!rejected.Load().ok, "a web manifest may only own <id>/index.html");
    }
    auto mismatched = original;
    mismatched["items"][0]["item"]["id"] = "different-id";
    WriteText(manifestPath, mismatched.dump());
    Library rejected(root.u8string());
    Expect(!rejected.Load().ok, "the entry ID must match the owned folder name");
    auto protectedWeb = original;
    protectedWeb["items"][0]["protectedMedia"] = true;
    WriteText(manifestPath, protectedWeb.dump());
    Library protectedLoad(root.u8string());
    Expect(!protectedLoad.Load().ok, "web entries are never protected official media");
    WriteText(manifestPath, original.dump());
    Library restored(root.u8string());
    Expect(restored.Load().ok && restored.Items().size() == 1, "the original manifest remains valid");
}
void OfficialCatalogCannotProduceWeb() {
    Json record = {{"id", "web-page"}, {"title", "Web page"},
        {"downloadUrl", "https://static.lumedesktop.com/lume/web-page.html"},
        {"sizeBytes", 3}, {"width", 0}, {"height", 0},
        {"sha256", std::string(64, 'a')}};
    const auto manifest = Json{{"wallpapers", Json::array({record})}};
    Expect(!ParseCatalog(manifest.dump()).error.empty(),
        "official catalogs still accept image and video extensions only");
}
void OversizeIsRejected(const fs::path& base) {
    const auto root = base / "oversize";
    const auto source = base / "oversize-page";
    MakePage(source);
    const auto large = source / "large.bin";
    { std::ofstream out(large, std::ios::binary); out << 'x'; }
    std::error_code error;
    fs::resize_file(large, kMaxWebWallpaperBytes + 1, error);
    Expect(!error, "create an oversized fixture");
    Library library(root.u8string());
    const auto imported = library.ImportWeb(source.u8string());
    Expect(!imported.ok && imported.error == "WALLPAPER_IMPORT_SIZE",
        "the 256 MB limit is enforced before copying");
    Expect(library.Items().empty() && MediaEntries(root) == 0, "an oversized import leaves nothing behind");
    fs::remove(large, error);
}
void FileCountIsRejected(const fs::path& base) {
    const auto root = base / "file-count";
    const auto source = base / "many-files-page";
    MakePage(source);
    fs::create_directories(source / "assets");
    for (std::size_t index = 0; index <= kMaxWebWallpaperFiles; ++index) {
        const auto name = "assets/f" + std::to_string(index) + ".txt";
        std::ofstream out(source / fs::u8path(name), std::ios::binary);
        out << 'a';
        if (!out) { std::cerr << "FAIL: write file-count fixture\n"; std::exit(1); }
    }
    Library library(root.u8string());
    const auto imported = library.ImportWeb(source.u8string());
    Expect(!imported.ok && imported.error == "WALLPAPER_IMPORT_LIMIT",
        "the file-count limit is enforced before copying");
    Expect(library.Items().empty() && MediaEntries(root) == 0, "a rejected file count leaves nothing behind");
}
void CancelledImportCopiesNothing(const fs::path& base) {
    const auto root = base / "cancelled";
    const auto source = base / "cancelled-page";
    MakePage(source);
    Library library(root.u8string());
    std::atomic<bool> cancelled{true};
    const auto imported = library.ImportWeb(source.u8string(), &cancelled);
    Expect(!imported.ok && imported.error == "WALLPAPER_CANCELLED",
        "a pre-cancelled import is reported as cancelled");
    Expect(library.Items().empty() && MediaEntries(root) == 0, "cancellation copies nothing");
}
void LinkedEntriesAreRejected(const fs::path& base) {
    const auto root = base / "linked";
    const auto source = base / "linked-page";
    MakePage(source);
    const auto outside = base / "outside.txt";
    WriteText(outside, "outside");
    std::error_code error;
    fs::create_symlink(outside, source / "link.txt", error);
    if (error) {
        // Creating symlinks needs Developer Mode or elevation. The manifest
        // path checks above still cover traversal; skip only the link case.
        std::cout << "symlink fixture unavailable; skipped link rejection\n";
        return;
    }
    Library library(root.u8string());
    const auto imported = library.ImportWeb(source.u8string());
    Expect(!imported.ok && imported.error == "WALLPAPER_IMPORT_LINK",
        "a linked source entry is rejected");
    Expect(library.Items().empty() && MediaEntries(root) == 0, "a linked import leaves nothing behind");
}
void DuplicateOwnedFolderIsRejected(const fs::path& base) {
    const auto root = base / "duplicate-folder";
    const auto source = base / "duplicate-page";
    MakePage(source);
    Library library(root.u8string());
    const auto imported = library.ImportWeb(source.u8string());
    Expect(imported.ok, "prepare a valid web entry for duplication");
    const auto manifestPath = root / "library.json";
    auto duplicate = Json::parse(ReadText(manifestPath));
    auto record = duplicate["items"][0];
    record["item"]["id"] = "another-id";
    duplicate["items"].push_back(record);
    WriteText(manifestPath, duplicate.dump());
    Library rejected(root.u8string());
    Expect(!rejected.Load().ok, "two entries cannot own one web folder");
}
void WebUrlRoundTrip(const fs::path& base) {
    const auto root = base / "web-url";
    Library library(root.u8string());
    Expect(library.Load().ok, "empty library before URL import");
    for (const auto* invalid : {"", "ftp://example.com", "file:///C:/index.html",
             "javascript:alert(1)", "http://user:pass@example.com", "https://example.com/a b"}) {
        const auto rejected = library.ImportWebUrl(invalid);
        Expect(!rejected.ok && rejected.error == "WALLPAPER_IMPORT_URL_INVALID",
            "an invalid URL import is rejected with an explicit code");
    }
    Expect(library.Items().empty(), "rejected URL imports add nothing");
    const std::string url = "https://example.com/wallpaper/demo?theme=dark";
    const auto imported = library.ImportWebUrl(url);
    Expect(imported.ok && !imported.id.empty() && imported.path.empty(),
        "import a valid URL without a local file path");
    const auto entry = library.Find(imported.id);
    Expect(entry && entry->imported && !entry->protectedMedia &&
        entry->item.kind == MediaKind::Web && entry->webUrl == url &&
        entry->localPath.empty() && entry->item.sizeBytes == 0,
        "a URL entry carries only its remote address");
    Expect(entry->item.title == "example.com/wallpaper/demo", "a URL entry derives a readable title");
    const auto playable = library.ResolvePlayablePath(imported.id);
    Expect(playable.ok && playable.path == url, "a URL entry resolves its remote address");
    const auto duplicate = library.ImportWebUrl(url);
    Expect(duplicate.ok && duplicate.id == imported.id && library.Items().size() == 1,
        "importing the same URL again returns the existing entry");
    const auto manifestPath = root / "library.json";
    const auto manifest = Json::parse(ReadText(manifestPath));
    Expect(manifest["items"][0]["file"] == "" && manifest["items"][0]["webUrl"] == url,
        "the manifest stores an empty file and the remote URL");
    Library reopened(root.u8string());
    Expect(reopened.Load().ok && reopened.Items().size() == 1 &&
        reopened.Find(imported.id)->webUrl == url &&
        reopened.ResolvePlayablePath(imported.id).path == url,
        "a URL entry survives a library reload");
    Expect(reopened.Remove(imported.id).ok && reopened.Items().empty() &&
        MediaEntries(root) == 0, "removing a URL entry leaves no local media");
    Library finalLoad(root.u8string());
    Expect(finalLoad.Load().ok && finalLoad.Items().empty(), "URL removal persists");
}
void WebUrlAndLocalCoexist(const fs::path& base) {
    const auto root = base / "web-url-coexist";
    const auto source = base / "coexist-page";
    MakePage(source);
    Library library(root.u8string());
    Expect(library.Load().ok, "load an empty library before coexistence check");
    const auto remote = library.ImportWebUrl("http://localhost:8080/page.html");
    const auto local = library.ImportWeb(source.u8string());
    Expect(remote.ok && local.ok && library.Items().size() == 2,
        "a URL entry and a local folder entry can coexist");
    Expect(library.Remove(remote.id).ok && library.Items().size() == 1,
        "removing the URL entry keeps local entries");
    Expect(library.ResolvePlayablePath(local.id).ok && fs::is_regular_file(local.path),
        "removing a URL entry never deletes local web files");
    Expect(library.Remove(local.id).ok && library.Items().empty(),
        "local entry still removes normally");
}
void WebUrlManifestValidation(const fs::path& base) {
    const auto root = base / "web-url-manifest";
    Library library(root.u8string());
    const auto imported = library.ImportWebUrl("https://example.com/page");
    Expect(imported.ok, "prepare a URL entry for manifest checks");
    const auto manifestPath = root / "library.json";
    const auto original = Json::parse(ReadText(manifestPath));
    const auto reject = [&](const Json& damaged, const char* reason) {
        WriteText(manifestPath, damaged.dump());
        Library rejected(root.u8string());
        const auto loaded = rejected.Load();
        Expect(!loaded.ok && loaded.error == "WALLPAPER_LIBRARY_URL", reason);
    };
    auto withFile = original;
    withFile["items"][0]["file"] = imported.id + "/index.html";
    reject(withFile, "a URL entry may not also claim a local file");
    auto invalidUrl = original;
    invalidUrl["items"][0]["webUrl"] = "javascript:alert(1)";
    reject(invalidUrl, "a stored URL is revalidated on load");
    auto numericUrl = original;
    numericUrl["items"][0]["webUrl"] = 12;
    reject(numericUrl, "a non-string stored URL is rejected");
    auto wrongKind = original;
    wrongKind["items"][0]["item"]["kind"] = "image";
    reject(wrongKind, "only web entries may carry a webUrl");
    auto duplicate = original;
    auto copy = duplicate["items"][0];
    copy["item"]["id"] = "another-url-id";
    duplicate["items"].push_back(copy);
    reject(duplicate, "two entries cannot share one remote URL");
    auto protectedWeb = original;
    protectedWeb["items"][0]["protectedMedia"] = true;
    WriteText(manifestPath, protectedWeb.dump());
    Library protectedLoad(root.u8string());
    Expect(!protectedLoad.Load().ok, "URL entries are never protected official media");
    auto sized = original;
    sized["items"][0]["item"]["sizeBytes"] = 1;
    WriteText(manifestPath, sized.dump());
    Library sizedLoad(root.u8string());
    Expect(!sizedLoad.Load().ok, "a URL entry cannot declare copied bytes");
    WriteText(manifestPath, original.dump());
    Library restored(root.u8string());
    Expect(restored.Load().ok && restored.Items().size() == 1,
        "the original URL manifest remains valid");
}
void DownloadRegistrationWithUrlEntry(const fs::path& base) {
    const auto root = base / "web-url-download";
    fs::create_directories(root / "media");
    Library library(root.u8string());
    Expect(library.Load().ok && library.ImportWebUrl("https://example.com/page").ok,
        "prepare a library containing a URL entry");
    const auto encrypted = root / "media" / "forest-2.apk";
    { std::ofstream out(encrypted, std::ios::binary); out << "LUMEWP02fixture"; }
    const Json record = {{"id", "forest-2"}, {"title", "Forest"}, {"type", "video"},
        {"fileName", "forest.mp4"}, {"sizeBytes", 3},
        {"sha256", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"width", 1920}, {"height", 1080},
        {"thumbnailUrl", "https://static.lumedesktop.com/lume/forest.jpg"},
        {"downloadUrl", "https://static.lumedesktop.com/lume/forest.mp4"}};
    const auto parsed = ParseCatalog(Json{{"wallpapers", Json::array({record})}}.dump());
    Expect(parsed.error.empty() && parsed.items.size() == 1, "prepare a catalog fixture");
    const auto registered = library.RegisterDownload(parsed.items.front(), encrypted.u8string());
    Expect(registered.ok && library.Items().size() == 2,
        "downloading another wallpaper ignores the empty URL entry path");
}
}
int main() {
    const auto fixtureRoot = fs::absolute(fs::current_path() / "build-artifacts" / "fixtures");
    const auto base = fixtureRoot / ("sillune-wallpaper-web-library-test-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(base);
    ImportRoundTrip(base);
    UppercaseIndex(base);
    MissingIndexIsRejected(base);
    PathShapeIsValidated(base);
    OfficialCatalogCannotProduceWeb();
    OversizeIsRejected(base);
    FileCountIsRejected(base);
    CancelledImportCopiesNothing(base);
    LinkedEntriesAreRejected(base);
    DuplicateOwnedFolderIsRejected(base);
    WebUrlRoundTrip(base);
    WebUrlAndLocalCoexist(base);
    WebUrlManifestValidation(base);
    DownloadRegistrationWithUrlEntry(base);
    Expect(fs::weakly_canonical(base).parent_path() == fs::weakly_canonical(fixtureRoot),
        "fixture cleanup remains in explicitly owned directory");
    fs::remove_all(base);
    std::cout << "wallpaper web library tests passed\n";
}
