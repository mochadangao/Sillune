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
    Expect(fs::weakly_canonical(base).parent_path() == fs::weakly_canonical(fixtureRoot),
        "fixture cleanup remains in explicitly owned directory");
    fs::remove_all(base);
    std::cout << "wallpaper web library tests passed\n";
}
