#include "core/wallpaper/library.h"
#include "core/wallpaper/wallpaper_id_policy.h"
#include "core/wallpaper/web_url_policy.h"
#include "vendor/nlohmann/json.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace sillune::wallpaper {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr std::size_t kMaxLibraryBytes = 32u * 1024u * 1024u;
std::atomic<std::uint64_t> sequence{0};
LibraryResult Error(const char* error) { return {false, {}, {}, error}; }
std::string Unique() {
    return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
        "-" + std::to_string(++sequence);
}
bool Read(const fs::path& path, std::string& result) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    const auto size = file.tellg();
    if (size < 0 || static_cast<std::uint64_t>(size) > kMaxLibraryBytes) return false;
    result.resize(static_cast<std::size_t>(size));
    file.seekg(0);
    return static_cast<bool>(file.read(result.data(), static_cast<std::streamsize>(result.size())));
}
bool AtomicReplace(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#else
    std::error_code error; fs::rename(from, to, error); return !error;
#endif
}
bool WriteFlushed(const fs::path& path, const std::string& value) {
#ifdef _WIN32
    const auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = value.size() <= MAXDWORD &&
        WriteFile(file, value.data(), static_cast<DWORD>(value.size()), &written, nullptr) &&
        written == value.size() && FlushFileBuffers(file);
    CloseHandle(file);
    return ok;
#else
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(value.data(), static_cast<std::streamsize>(value.size())); file.flush();
    return static_cast<bool>(file);
#endif
}
std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); }); return value;
}
bool Owned(const std::string& root, const fs::path& value, bool mustExist = true) {
    if (root.empty() || value.empty() || !value.is_absolute()) return false;
    std::error_code error;
    const auto media = fs::weakly_canonical(fs::u8path(root) / "media", error);
    if (error) return false;
    const auto resolved = fs::weakly_canonical(value, error);
    if (error || resolved.parent_path() != media) return false;
    const auto status = fs::symlink_status(value, error);
    if (status.type() == fs::file_type::not_found && !mustExist) return true;
    if (fs::is_symlink(status) || error) return false;
    return !mustExist || fs::is_regular_file(value, error);
}
// Junctions are reparse points but std::filesystem does not always classify
// them as symlinks, so the attribute is the authoritative check on Windows.
bool IsReparsePoint(const fs::path& path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    std::error_code error;
    return fs::is_symlink(fs::symlink_status(path, error));
#endif
}
// A web entry owns exactly <root>/media/<id>/index.html. Nothing outside that
// one folder may be reached, and no component may be a link.
bool OwnedWeb(const std::string& root, const fs::path& index, bool mustExist = true) {
    if (root.empty() || index.empty() || !index.is_absolute()) return false;
    std::error_code error;
    const auto media = fs::weakly_canonical(fs::u8path(root) / "media", error);
    if (error) return false;
    const auto directory = index.parent_path();
    const auto resolvedDirectory = fs::weakly_canonical(directory, error);
    if (error || resolvedDirectory.parent_path() != media) return false;
    if (Lower(index.filename().u8string()) != "index.html") return false;
    if (IsReparsePoint(directory)) return false;
    const auto status = fs::symlink_status(index, error);
    if (status.type() == fs::file_type::not_found) return !mustExist;
    if (error || fs::is_symlink(status) || IsReparsePoint(index)) return false;
    return !mustExist || fs::is_regular_file(index, error);
}
bool OwnedWebDirectory(const std::string& root, const fs::path& directory) {
    if (root.empty() || directory.empty() || !directory.is_absolute()) return false;
    std::error_code error;
    const auto media = fs::weakly_canonical(fs::u8path(root) / "media", error);
    if (error) return false;
    const auto resolved = fs::weakly_canonical(directory, error);
    return !error && resolved.parent_path() == media && !IsReparsePoint(directory);
}
struct WebTreeInfo {
    std::uint64_t bytes = 0;
    std::size_t files = 0;
    std::string indexName;
};
// Validates the whole tree before anything is copied, so an oversized or
// linked source never leaves a partial import behind.
bool InspectWebTree(const fs::path& source, WebTreeInfo& info, std::string& error) {
    std::error_code ec;
    if (!fs::is_directory(source, ec) || ec) { error = "WALLPAPER_IMPORT_MISSING"; return false; }
    if (IsReparsePoint(source)) { error = "WALLPAPER_IMPORT_LINK"; return false; }
    fs::recursive_directory_iterator it(source, fs::directory_options::skip_permission_denied, ec);
    if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
    const fs::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
        if (it.depth() > kMaxWebWallpaperDepth) { error = "WALLPAPER_IMPORT_LIMIT"; return false; }
        const auto& entry = *it;
        if (IsReparsePoint(entry.path())) { error = "WALLPAPER_IMPORT_LINK"; return false; }
        if (entry.is_directory(ec)) {
            if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
            continue;
        }
        if (!entry.is_regular_file(ec) || ec) { error = "WALLPAPER_IMPORT_FORMAT"; return false; }
        if (++info.files > kMaxWebWallpaperFiles) { error = "WALLPAPER_IMPORT_LIMIT"; return false; }
        const auto size = entry.file_size(ec);
        if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
        if (size > kMaxWebWallpaperBytes - info.bytes) { error = "WALLPAPER_IMPORT_SIZE"; return false; }
        info.bytes += size;
        if (it.depth() == 0 && Lower(entry.path().filename().u8string()) == "index.html")
            info.indexName = entry.path().filename().u8string();
    }
    if (info.indexName.empty()) { error = "WALLPAPER_IMPORT_INDEX"; return false; }
    return true;
}
bool CopyWebFile(const fs::path& source, const fs::path& target,
                 const std::atomic<bool>* cancel, std::string& error) {
    std::error_code ec;
    const auto size = fs::file_size(source, ec);
    if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
    std::ifstream input(source, std::ios::binary);
    std::ofstream output(target, std::ios::binary | std::ios::trunc);
    if (!input || !output) { error = "WALLPAPER_IMPORT_COPY"; return false; }
    std::array<char, 64u * 1024u> buffer{};
    std::uint64_t copied = 0;
    while (input && !(cancel && cancel->load())) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (!count) break;
        // A source that grows while it is copied must not exceed what was
        // validated, or the import would bypass the size limit.
        if (static_cast<std::uint64_t>(count) > size - copied) {
            error = "WALLPAPER_IMPORT_COPY"; return false;
        }
        output.write(buffer.data(), count);
        copied += static_cast<std::uint64_t>(count);
    }
    output.flush();
    if (cancel && cancel->load()) { error = "WALLPAPER_CANCELLED"; return false; }
    if (!input.eof() || !output || copied != size) { error = "WALLPAPER_IMPORT_COPY"; return false; }
    return true;
}
bool CopyWebTree(const fs::path& source, const fs::path& staging,
                 const std::atomic<bool>* cancel, std::string& error) {
    std::error_code ec;
    fs::recursive_directory_iterator it(source, fs::directory_options::skip_permission_denied, ec);
    if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
    const fs::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
        if (cancel && cancel->load()) { error = "WALLPAPER_CANCELLED"; return false; }
        const auto relative = it->path().lexically_relative(source);
        for (const auto& component : relative)
            if (component == L"..") { error = "WALLPAPER_IMPORT_PATH"; return false; }
        // The tree was inspected before copying; re-check links here so a
        // source swapped mid-import cannot redirect the copy, including when a
        // directory became a junction after inspection.
        if (IsReparsePoint(it->path())) { error = "WALLPAPER_IMPORT_LINK"; return false; }
        const auto target = staging / relative;
        if (it->is_directory(ec)) {
            if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
            fs::create_directories(target, ec);
            if (ec) { error = "WALLPAPER_IMPORT_COPY"; return false; }
            continue;
        }
        if (ec) { error = "WALLPAPER_IMPORT_READ"; return false; }
        if (!it->is_regular_file(ec)) {
            error = "WALLPAPER_IMPORT_LINK"; return false;
        }
        fs::create_directories(target.parent_path(), ec);
        if (ec) { error = "WALLPAPER_IMPORT_COPY"; return false; }
        if (!CopyWebFile(it->path(), target, cancel, error)) return false;
    }
    return true;
}
bool Encrypted(const fs::path& path) {
    if (Lower(path.extension().u8string()) != ".apk") return false;
    std::ifstream input(path, std::ios::binary);
    std::array<char, 8> magic{};
    return input.read(magic.data(), magic.size()) &&
        std::string(magic.data(), magic.size()) == "LUMEWP02";
}
Json ItemJson(const CatalogItem& item) {
    const auto kind = item.kind == MediaKind::Video ? "video" :
        item.kind == MediaKind::Web ? "web" : "image";
    Json result = {{"id", item.id}, {"title", item.title},
        {"kind", kind},
        {"thumbnailUrl", item.thumbnailUrl}, {"downloadUrl", item.mediaUrl},
        {"width", item.width}, {"height", item.height},
        {"sizeBytes", item.sizeBytes}, {"sha256", item.sha256}};
    if (!item.heroThumbnailUrl.empty()) result["heroThumbnailUrl"] = item.heroThumbnailUrl;
    if (item.homeOrder) result["homeOrder"] = *item.homeOrder;
    return result;
}
bool ManifestShape(const Json& value) {
    return value.is_object() && value.contains("version") &&
        value["version"].is_number_integer() && value["version"] == 1 &&
        value.contains("items") && value["items"].is_array() &&
        value["items"].size() <= kMaxLibraryItems;
}
// A stored entry keeps the URL it was downloaded from, which may be a custom
// repository instead of the official CDN. Validate it against its own http(s)
// origin: re-applying the official policy would reject the entry and, with it,
// the whole library on the next start.
std::string StoredOrigin(const Json& item) {
    const auto url = item.value("downloadUrl", std::string{});
    const auto scheme = url.find("://");
    if (scheme == std::string::npos || scheme == 0) return {};
    const auto boundary = url.find_first_of("/?#", scheme + 3);
    return boundary == std::string::npos ? url : url.substr(0, boundary);
}
} // namespace

Library::Library(std::string root) {
    try {
        if (!root.empty()) root_ = fs::absolute(fs::u8path(root)).lexically_normal().u8string();
    } catch (...) { root_.clear(); }
}

namespace {
enum class ManifestState { Missing, Valid, Unsupported, Invalid };
struct ManifestData {
    ManifestState state = ManifestState::Invalid;
    bool readable = false;
    std::string error = "WALLPAPER_LIBRARY_INVALID";
    std::string text;
    std::vector<LibraryEntry> items;
};
ManifestData ReadManifest(const std::string& root, const fs::path& path) noexcept {
    ManifestData result;
    const auto fail = [&](const char* error) {
        result.error = error;
        return std::move(result);
    };
    try {
        if (!fs::exists(path)) {
            result.state = ManifestState::Missing; result.error.clear(); return result;
        }
        if (!Read(path, result.text)) return fail("WALLPAPER_LIBRARY_READ");
        result.readable = true;
        auto json = Json::parse(result.text, [](int depth, Json::parse_event_t, Json&) {
            if (depth > 24) throw std::invalid_argument("library depth");
            return true;
        });
        if (json.is_object() && json.contains("version") &&
            (!json["version"].is_number_integer() || json["version"] != 1)) {
            result.state = ManifestState::Unsupported;
            return fail("WALLPAPER_LIBRARY_SCHEMA");
        }
        if (!ManifestShape(json)) return fail("WALLPAPER_LIBRARY_SCHEMA");
        std::vector<LibraryEntry> next;
        std::set<std::string> ids;
        std::set<std::string> paths;
        std::set<std::string> urls;
        for (const auto& record : json["items"]) {
            if (!record.is_object()) return fail("WALLPAPER_LIBRARY_ITEM");
            LibraryEntry entry;
            entry.imported = record.at("imported").get<bool>();
            entry.protectedMedia = record.at("protectedMedia").get<bool>();
            if (entry.imported == entry.protectedMedia) return fail("WALLPAPER_LIBRARY_PROTECTION");
            const auto& metadata = record.at("item");
            // The declared kind decides which path shape an imported entry may
            // own, so it must be read before validating the file field.
            MediaKind importedKind = MediaKind::Image;
            if (entry.imported) {
                const auto kind = metadata.at("kind").get<std::string>();
                if (kind != "video" && kind != "image" && kind != "web")
                    return fail("WALLPAPER_LIBRARY_MEDIA");
                importedKind = kind == "video" ? MediaKind::Video :
                    kind == "web" ? MediaKind::Web : MediaKind::Image;
            }
            const bool web = entry.imported && importedKind == MediaKind::Web;
            std::string webUrl;
            if (record.contains("webUrl")) {
                if (!record["webUrl"].is_string()) return fail("WALLPAPER_LIBRARY_URL");
                webUrl = record["webUrl"].get<std::string>();
            }
            if (!webUrl.empty() && (!web || !IsValidWebWallpaperUrl(webUrl)))
                return fail("WALLPAPER_LIBRARY_URL");
            const bool remoteWeb = web && !webUrl.empty();
            if (remoteWeb && !urls.insert(webUrl).second) return fail("WALLPAPER_LIBRARY_URL");
            const auto name = record.at("file").get<std::string>();
            fs::path mediaPath;
            if (remoteWeb) {
                // A remote web wallpaper owns no local file; the manifest keeps
                // the field empty so the record shape stays uniform.
                if (!name.empty()) return fail("WALLPAPER_LIBRARY_URL");
                entry.webUrl = webUrl;
            } else {
                if (name.empty() || name.size() > 220 || name.find('\0') != std::string::npos)
                    return fail("WALLPAPER_LIBRARY_PATH");
                if (web) {
                    const auto slash = name.find('/');
                    if (slash == std::string::npos || slash == 0 ||
                        name.find('/', slash + 1) != std::string::npos ||
                        name.find('\\') != std::string::npos || name.find(':') != std::string::npos)
                        return fail("WALLPAPER_LIBRARY_PATH");
                    const auto directory = name.substr(0, slash);
                    const auto file = name.substr(slash + 1);
                    if (directory == "." || directory == ".." || directory.size() > 120 ||
                        Lower(file) != "index.html")
                        return fail("WALLPAPER_LIBRARY_PATH");
                    mediaPath = fs::u8path(root) / "media" / fs::u8path(directory) / fs::u8path(file);
                    if (!OwnedWeb(root, mediaPath, false)) return fail("WALLPAPER_LIBRARY_PATH");
                } else {
                    if (name.find_first_of("/\\:") != std::string::npos ||
                        name == "." || name == "..") return fail("WALLPAPER_LIBRARY_PATH");
                    mediaPath = fs::u8path(root) / "media" / fs::u8path(name);
                    if (!Owned(root, mediaPath, false)) return fail("WALLPAPER_LIBRARY_PATH");
                }
                const auto pathKey = Lower(web ? mediaPath.parent_path().filename().u8string() :
                    mediaPath.filename().u8string());
                if (!paths.insert(pathKey).second) return fail("WALLPAPER_LIBRARY_PATH");
                entry.localPath = mediaPath.u8string();
            }
            if (!entry.imported) {
                auto parsed = ParseCatalog(Json{{"wallpapers", Json::array({metadata})}}.dump(),
                    CatalogOrigin{StoredOrigin(metadata), {}});
                if (!parsed.error.empty()) return fail("WALLPAPER_LIBRARY_CATALOG");
                entry.item = std::move(parsed.items.front());
                if (mediaPath.extension() != ".apk") return fail("WALLPAPER_LIBRARY_PROTECTION");
            } else {
                entry.item.id = metadata.at("id").get<std::string>();
                entry.item.title = metadata.at("title").get<std::string>();
                entry.item.kind = importedKind;
                entry.item.sizeBytes = metadata.at("sizeBytes").get<std::uint64_t>();
                entry.item.width = metadata.value("width", 0u);
                entry.item.height = metadata.value("height", 0u);
                if (web) {
                    if (remoteWeb) {
                        if (entry.item.sizeBytes != 0) return fail("WALLPAPER_LIBRARY_MEDIA");
                    } else {
                        // The folder name must match the entry ID so Remove deletes
                        // exactly the directory this entry owns.
                        if (Lower(mediaPath.parent_path().filename().u8string()) !=
                            Lower(entry.item.id)) return fail("WALLPAPER_LIBRARY_PATH");
                        if (entry.item.sizeBytes > kMaxWebWallpaperBytes)
                            return fail("WALLPAPER_LIBRARY_MEDIA");
                    }
                } else {
                    CatalogItem probe; probe.mediaUrl = mediaPath.u8string();
                    if (MediaExtension(probe).empty() || !entry.item.sizeBytes ||
                        entry.item.sizeBytes > kMaxWallpaperBytes)
                        return fail("WALLPAPER_LIBRARY_MEDIA");
                }
                if (entry.item.title.empty() || entry.item.title.size() > 512)
                    return fail("WALLPAPER_LIBRARY_MEDIA");
            }
            if (!IsSafeWallpaperId(entry.item.id) || !ids.insert(Lower(entry.item.id)).second)
                return fail("WALLPAPER_LIBRARY_ID");
            next.push_back(std::move(entry));
        }
        result.items = std::move(next);
        result.state = ManifestState::Valid; result.error.clear();
        return result;
    } catch (...) { return fail("WALLPAPER_LIBRARY_INVALID"); }
}
}

LibraryResult Library::Load() noexcept {
    try {
        if (root_.empty()) return Error("WALLPAPER_LIBRARY_ROOT");
        const auto directory = fs::u8path(root_);
        auto primary = ReadManifest(root_, directory / "library.json");
        if (primary.state == ManifestState::Valid) {
            items_ = std::move(primary.items); recovered_ = false;
            return {true, {}, {}, {}};
        }
        if (primary.state == ManifestState::Unsupported) return Error(primary.error.c_str());
        auto backup = ReadManifest(root_, directory / "library.json.bak");
        if (backup.state == ManifestState::Valid) {
            items_ = std::move(backup.items); recovered_ = true;
            return {true, {}, {}, {}};
        }
        if (primary.state != ManifestState::Missing) return Error(primary.error.c_str());
        if (backup.state != ManifestState::Missing) return Error("WALLPAPER_LIBRARY_BACKUP_INVALID");
        items_.clear(); recovered_ = false;
        return {true, {}, {}, {}};
    } catch (...) { return Error("WALLPAPER_LIBRARY_INVALID"); }
}

LibraryResult Library::Save() noexcept {
    fs::path staging, backupStaging;
    const auto cleanup = [&] {
        std::error_code error;
        if (!staging.empty()) fs::remove(staging, error);
        if (!backupStaging.empty()) fs::remove(backupStaging, error);
    };
    try {
        if (root_.empty() || items_.size() > kMaxLibraryItems) return Error("WALLPAPER_LIBRARY_ROOT");
        const auto directory = fs::u8path(root_);
        fs::create_directories(directory / "media");
        const auto target = directory / "library.json";
        Json records = Json::array();
        for (const auto& entry : items_) {
            const bool remoteWeb = entry.item.kind == MediaKind::Web && !entry.webUrl.empty();
            std::string file;
            if (remoteWeb) {
                if (!IsValidWebWallpaperUrl(entry.webUrl)) return Error("WALLPAPER_LIBRARY_URL");
                if (!entry.localPath.empty()) return Error("WALLPAPER_LIBRARY_PATH");
            } else {
                if (!entry.webUrl.empty()) return Error("WALLPAPER_LIBRARY_URL");
                const auto path = fs::u8path(entry.localPath);
                if (entry.item.kind == MediaKind::Web) {
                    if (!OwnedWeb(root_, path, false)) return Error("WALLPAPER_LIBRARY_PATH");
                    file = path.parent_path().filename().u8string() + "/" + path.filename().u8string();
                } else {
                    if (!Owned(root_, path, false)) return Error("WALLPAPER_LIBRARY_PATH");
                    file = path.filename().u8string();
                }
            }
            Json record = {{"item", ItemJson(entry.item)}, {"file", std::move(file)},
                {"imported", entry.imported}, {"protectedMedia", entry.protectedMedia}};
            if (remoteWeb) record["webUrl"] = entry.webUrl;
            records.push_back(std::move(record));
        }
        const auto text = Json{{"version", 1}, {"items", records}}.dump(2);
        if (text.size() > kMaxLibraryBytes) return Error("WALLPAPER_LIBRARY_SIZE");
        const auto primary = ReadManifest(root_, target);
        if (primary.state == ManifestState::Unsupported)
            return Error("WALLPAPER_LIBRARY_EXISTING_INVALID");
        if (primary.state != ManifestState::Valid) {
            const auto backup = ReadManifest(root_, directory / "library.json.bak");
            if (recovered_) {
                if (backup.state != ManifestState::Valid)
                    return Error("WALLPAPER_LIBRARY_BACKUP_INVALID");
                if (primary.state != ManifestState::Missing && !primary.readable)
                    return Error("WALLPAPER_LIBRARY_EXISTING_INVALID");
            } else if (primary.state != ManifestState::Missing || backup.state != ManifestState::Missing) {
                return Error("WALLPAPER_LIBRARY_EXISTING_INVALID");
            }
        }
        staging = directory / ("library.json." + Unique() + ".tmp");
        if (!WriteFlushed(staging, text)) {
            cleanup();
            return Error("WALLPAPER_LIBRARY_WRITE");
        }
        if (primary.state == ManifestState::Valid) {
            backupStaging = directory / ("library.json.bak." + Unique() + ".tmp");
            if (!WriteFlushed(backupStaging, primary.text) ||
                !AtomicReplace(backupStaging, directory / "library.json.bak")) {
                cleanup();
                return Error("WALLPAPER_LIBRARY_BACKUP");
            }
        } else if (primary.state == ManifestState::Invalid) {
            // Keep the damaged original for inspection without sacrificing the
            // validated backup used for recovery.
            const auto preserved = directory / ("library.json.corrupt." + Unique());
            if (!WriteFlushed(preserved, primary.text)) {
                std::error_code error; fs::remove(preserved, error); cleanup();
                return Error("WALLPAPER_LIBRARY_RECOVERY_PRESERVE");
            }
        }
        if (!AtomicReplace(staging, target)) {
            cleanup();
            return Error("WALLPAPER_LIBRARY_REPLACE");
        }
        recovered_ = false;
        return {true, {}, {}, {}};
    } catch (...) {
        cleanup();
        return Error("WALLPAPER_LIBRARY_SAVE");
    }
}

LibraryResult Library::ImportLocal(const std::string& value, const std::atomic<bool>* cancel) noexcept {
    fs::path copied;
    try {
        const auto cancelled = [&] { return cancel && cancel->load(); };
        if (cancelled()) return Error("WALLPAPER_CANCELLED");
        if (root_.empty() || value.empty() || value.find('\0') != std::string::npos ||
            items_.size() >= kMaxLibraryItems) return Error("WALLPAPER_IMPORT_PATH");
        const auto source = fs::u8path(value);
        if (!fs::is_regular_file(source)) return Error("WALLPAPER_IMPORT_MISSING");
        const auto size = fs::file_size(source);
        if (!size || size > kMaxWallpaperBytes) return Error("WALLPAPER_IMPORT_SIZE");
        CatalogItem item;
        item.mediaUrl = source.u8string();
        const auto ext = MediaExtension(item);
        if (ext.empty()) return Error("WALLPAPER_IMPORT_FORMAT");
        item.mediaUrl.clear();
        item.id = "custom-" + Unique();
        item.title = source.stem().u8string();
        if (item.title.empty() || item.title.size() > 512) return Error("WALLPAPER_IMPORT_TITLE");
        item.sizeBytes = size;
        item.kind = ext == ".mp4" || ext == ".webm" || ext == ".mov" || ext == ".m4v" ||
            ext == ".mkv" || ext == ".avi"
            ? MediaKind::Video : MediaKind::Image;
        const auto media = fs::u8path(root_) / "media";
        fs::create_directories(media);
        copied = media / fs::u8path(item.id + ext);
        bool copiedOk = true;
        {
            std::ifstream input(source, std::ios::binary);
            std::ofstream output(copied, std::ios::binary);
            std::array<char, 64u * 1024u> buffer{};
            std::uint64_t copiedBytes = 0;
            while (input && output && !cancelled()) {
                input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
                const auto count = input.gcount();
                if (!count) break;
                if (static_cast<std::uint64_t>(count) > size - copiedBytes) { copiedOk = false; break; }
                output.write(buffer.data(), count); copiedBytes += static_cast<std::uint64_t>(count);
            }
            output.flush();
            copiedOk = copiedOk && input.eof() && bool(output) && copiedBytes == size && !cancelled();
        }
        if (!copiedOk || fs::file_size(copied) != size) {
            std::error_code error; fs::remove(copied, error);
            return Error(cancelled() ? "WALLPAPER_CANCELLED" : "WALLPAPER_IMPORT_COPY");
        }
        if (cancelled()) {
            std::error_code error; fs::remove(copied, error); return Error("WALLPAPER_CANCELLED");
        }
        items_.push_back({item, copied.u8string(), true, false});
        auto saved = Save();
        if (!saved.ok) {
            items_.pop_back(); std::error_code error; fs::remove(copied, error); return saved;
        }
        return {true, item.id, copied.u8string(), {}};
    } catch (...) {
        if (!copied.empty()) { std::error_code error; fs::remove(copied, error); }
        return Error("WALLPAPER_IMPORT_FAILED");
    }
}

LibraryResult Library::ImportWeb(const std::string& value, const std::atomic<bool>* cancel) noexcept {
    fs::path staging, target;
    try {
        if (cancel && cancel->load()) return Error("WALLPAPER_CANCELLED");
        if (root_.empty() || value.empty() || value.find('\0') != std::string::npos ||
            items_.size() >= kMaxLibraryItems) return Error("WALLPAPER_IMPORT_PATH");
        const auto source = fs::absolute(fs::u8path(value)).lexically_normal();
        WebTreeInfo info;
        std::string failure;
        if (!InspectWebTree(source, info, failure)) return Error(failure.c_str());
        if (cancel && cancel->load()) return Error("WALLPAPER_CANCELLED");
        CatalogItem item;
        item.id = "custom-" + Unique();
        item.title = source.filename().u8string();
        if (item.title.empty()) item.title = item.id;
        if (item.title.size() > 512) item.title.resize(512);
        item.kind = MediaKind::Web;
        item.sizeBytes = info.bytes;
        const auto media = fs::u8path(root_) / "media";
        std::error_code ec;
        fs::create_directories(media, ec);
        if (ec) return Error("WALLPAPER_IMPORT_COPY");
        staging = media / (item.id + ".tmp");
        target = media / item.id;
        fs::remove_all(staging, ec);
        fs::create_directories(staging, ec);
        if (ec) { fs::remove_all(staging, ec); return Error("WALLPAPER_IMPORT_COPY"); }
        if (!CopyWebTree(source, staging, cancel, failure)) {
            std::error_code cleanup; fs::remove_all(staging, cleanup);
            return Error(failure.c_str());
        }
        if (!fs::is_regular_file(staging / fs::u8path(info.indexName), ec) || ec) {
            std::error_code cleanup; fs::remove_all(staging, cleanup);
            return Error("WALLPAPER_IMPORT_INDEX");
        }
        if (cancel && cancel->load()) {
            std::error_code cleanup; fs::remove_all(staging, cleanup);
            return Error("WALLPAPER_CANCELLED");
        }
        if (!AtomicReplace(staging, target)) {
            std::error_code cleanup; fs::remove_all(staging, cleanup);
            return Error("WALLPAPER_IMPORT_COPY");
        }
        const auto index = target / fs::u8path(info.indexName);
        items_.push_back({item, index.u8string(), true, false});
        auto saved = Save();
        if (!saved.ok) {
            items_.pop_back();
            std::error_code cleanup; fs::remove_all(target, cleanup);
            return saved;
        }
        return {true, item.id, index.u8string(), {}};
    } catch (...) {
        std::error_code cleanup;
        if (!staging.empty()) fs::remove_all(staging, cleanup);
        if (!target.empty()) fs::remove_all(target, cleanup);
        return Error("WALLPAPER_IMPORT_FAILED");
    }
}

LibraryResult Library::ImportWebUrl(const std::string& url) noexcept {
    try {
        if (!IsValidWebWallpaperUrl(url)) return Error("WALLPAPER_IMPORT_URL_INVALID");
        if (root_.empty()) return Error("WALLPAPER_LIBRARY_ROOT");
        const auto duplicate = std::find_if(items_.begin(), items_.end(),
            [&url](const auto& entry) {
                return entry.item.kind == MediaKind::Web && entry.imported &&
                    entry.webUrl == url;
            });
        if (duplicate != items_.end()) return {true, duplicate->item.id, {}, {}};
        if (items_.size() >= kMaxLibraryItems) return Error("WALLPAPER_IMPORT_LIMIT");
        CatalogItem item;
        item.id = "custom-" + Unique();
        item.title = WebWallpaperUrlTitle(url);
        if (item.title.empty()) item.title = item.id;
        item.kind = MediaKind::Web;
        item.sizeBytes = 0;
        const auto id = item.id;
        items_.push_back({item, {}, true, false, url});
        auto saved = Save();
        if (!saved.ok) {
            items_.pop_back();
            return saved;
        }
        return {true, id, {}, {}};
    } catch (...) {
        return Error("WALLPAPER_IMPORT_FAILED");
    }
}

std::optional<LibraryEntry> Library::Find(const std::string& id) const noexcept {
    try {
        const auto found = std::find_if(items_.begin(), items_.end(),
            [&id](const auto& entry) { return entry.item.id == id; });
        return found == items_.end() ? std::optional<LibraryEntry>{} : *found;
    } catch (...) { return {}; }
}

LibraryResult Library::ResolvePlayablePath(const std::string& id) const noexcept {
    try {
        const auto entry = Find(id);
        if (!entry) return Error("WALLPAPER_NOT_FOUND");
        if (entry->item.kind == MediaKind::Web) {
            if (!entry->webUrl.empty()) {
                if (!IsValidWebWallpaperUrl(entry->webUrl))
                    return Error("WALLPAPER_WEB_URL_INVALID");
                return {true, id, entry->webUrl, {}};
            }
            if (!OwnedWeb(root_, fs::u8path(entry->localPath))) return Error("WALLPAPER_FILE_MISSING");
            return {true, id, entry->localPath, {}};
        }
        if (!Owned(root_, fs::u8path(entry->localPath))) return Error("WALLPAPER_FILE_MISSING");
        if (entry->protectedMedia) {
            if (!Encrypted(fs::u8path(entry->localPath))) return Error("WALLPAPER_PROTECTED_FILE_INVALID");
            if (!protectedResolver_) return Error("WALLPAPER_PROTECTION_UNAVAILABLE");
            return protectedResolver_(*entry);
        }
        return {true, id, entry->localPath, {}};
    } catch (...) { return Error("WALLPAPER_RESOLVE_FAILED"); }
}

LibraryResult Library::RegisterDownload(const CatalogItem& item, const std::string& value,
    const std::string& catalogSource) noexcept {
    fs::path path;
    bool cleanupPath = false;
    const auto cleanup = [&] {
        if (cleanupPath) {
            std::error_code error;
            fs::remove(path, error);
        }
    };
    try {
        path = fs::u8path(value);
        if (!Owned(root_, path) || !Encrypted(path)) return Error("WALLPAPER_PROTECTED_FILE_INVALID");
        const auto normalizedPath = Lower(path.lexically_normal().u8string());
        const auto alreadyTracked = std::any_of(items_.begin(), items_.end(),
            [&](const auto& entry) {
                if (entry.localPath.empty()) return false;
                return Lower(fs::u8path(entry.localPath).lexically_normal().u8string()) == normalizedPath;
            });
        cleanupPath = !alreadyTracked;
        auto parsed = ParseCatalog(Json{{"wallpapers", Json::array({ItemJson(item)})}}.dump(),
            CatalogOrigin{catalogSource, {}});
        if (!parsed.error.empty()) { cleanup(); return Error("WALLPAPER_LIBRARY_CATALOG"); }
        const auto identity = Lower(item.id);
        const auto filename = Lower(path.filename().u8string());
        for (const auto& entry : items_) {
            if (Lower(entry.item.id) == identity && (entry.item.id != item.id || entry.imported))
                { cleanup(); return Error("WALLPAPER_LIBRARY_ID"); }
            if (entry.item.id != item.id && !entry.localPath.empty() &&
                Lower(fs::u8path(entry.localPath).filename().u8string()) == filename)
                { cleanup(); return Error("WALLPAPER_LIBRARY_PATH"); }
        }
        auto previous = items_;
        std::vector<fs::path> replacedPaths;
        for (const auto& entry : previous) {
            if (!entry.localPath.empty() && entry.item.id == item.id &&
                Lower(fs::u8path(entry.localPath).lexically_normal().u8string()) != normalizedPath)
                replacedPaths.push_back(fs::u8path(entry.localPath));
        }
        items_.erase(std::remove_if(items_.begin(), items_.end(),
            [&item](const auto& entry) { return entry.item.id == item.id; }), items_.end());
        items_.push_back({item, path.u8string(), false, true});
        auto saved = Save();
        if (!saved.ok) { items_ = std::move(previous); cleanup(); return saved; }
        for (const auto& replaced : replacedPaths) {
            std::error_code removeError;
            if (fs::is_regular_file(replaced, removeError) && !fs::remove(replaced, removeError)) {
                items_ = std::move(previous);
                const auto rollback = Save();
                cleanup();
                return Error(rollback.ok ? "WALLPAPER_FILE_BUSY" : "WALLPAPER_LIBRARY_ROLLBACK");
            }
        }
        cleanupPath = false;
        return {true, item.id, path.u8string(), {}};
    } catch (...) { cleanup(); return Error("WALLPAPER_LIBRARY_REGISTER"); }
}

LibraryResult Library::Remove(const std::string& id) noexcept {
    try {
        const auto entry = Find(id);
        if (!entry) return Error("WALLPAPER_NOT_FOUND");
        const bool web = entry->item.kind == MediaKind::Web;
        const bool remoteWeb = web && !entry->webUrl.empty();
        const auto index = fs::u8path(entry->localPath);
        const auto directory = index.parent_path();
        if (remoteWeb) {
            // Remote pages own no files; removing the manifest entry is enough.
        } else if (web) {
            if (!OwnedWebDirectory(root_, directory) ||
                Lower(directory.filename().u8string()) != Lower(entry->item.id))
                return Error("WALLPAPER_LIBRARY_PATH");
        } else if (!Owned(root_, index, false)) {
            return Error("WALLPAPER_LIBRARY_PATH");
        }
        auto previous = items_;
        items_.erase(std::remove_if(items_.begin(), items_.end(),
            [&id](const auto& row) { return row.item.id == id; }), items_.end());
        auto saved = Save();
        if (!saved.ok) { items_ = std::move(previous); return saved; }
        if (remoteWeb) return {true, id, {}, {}};
        std::error_code error;
        if (web) fs::remove_all(directory, error);
        else fs::remove(index, error);
        if (error) {
            items_ = std::move(previous);
            const auto rollback = Save();
            return Error(rollback.ok ? "WALLPAPER_FILE_BUSY" : "WALLPAPER_LIBRARY_ROLLBACK");
        }
        return {true, id, {}, {}};
    } catch (...) { return Error("WALLPAPER_LIBRARY_REMOVE"); }
}

void Library::SetProtectedResolver(ProtectedResolver resolver) noexcept {
    try { protectedResolver_ = std::move(resolver); } catch (...) {}
}
} // namespace sillune::wallpaper
