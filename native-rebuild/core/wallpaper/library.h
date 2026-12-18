#pragma once

#include "core/wallpaper/catalog.h"

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sillune::wallpaper {

// A web wallpaper is a local folder copied under media/<id>/ as a whole.
// The entry point is the folder's index.html (case-insensitive).
inline constexpr std::uint64_t kMaxWebWallpaperBytes = 256ull * 1024ull * 1024ull;
inline constexpr std::size_t kMaxWebWallpaperFiles = 2000u;
inline constexpr unsigned kMaxWebWallpaperDepth = 16u;

struct LibraryEntry {
    CatalogItem item;
    // Absolute UTF-8 local file underneath this library root. Empty for a
    // remote URL web wallpaper.
    std::string localPath;
    bool imported = false;
    bool protectedMedia = true;
    // Set only for imported web wallpapers that point at a remote http(s) page
    // instead of a copied local folder.
    std::string webUrl;
};

struct LibraryResult {
    bool ok = false;
    std::string id;
    std::string path;
    std::string error;
};

// All calls are serialized by the owning wallpaper actor.
class Library final {
public:
    // Official media remain encrypted at rest. The resolver returns the owning
    // native protected-media service's capability URL, never a cleartext file.
    using ProtectedResolver = std::function<LibraryResult(const LibraryEntry&)>;
    explicit Library(std::string root);
    LibraryResult Load() noexcept;
    LibraryResult Save() noexcept;
    LibraryResult ImportLocal(const std::string& path, const std::atomic<bool>* cancel = nullptr) noexcept;
    // Imports a folder as a web wallpaper. The folder must contain index.html
    // and is copied recursively without following links or reparse points.
    LibraryResult ImportWeb(const std::string& path, const std::atomic<bool>* cancel = nullptr) noexcept;
    // Adds a remote http(s) page as a web wallpaper without copying files.
    // Importing the exact same URL again returns the existing entry.
    LibraryResult ImportWebUrl(const std::string& url) noexcept;
    LibraryResult Remove(const std::string& id) noexcept;
    std::optional<LibraryEntry> Find(const std::string& id) const noexcept;
    LibraryResult ResolvePlayablePath(const std::string& id) const noexcept;
    const std::vector<LibraryEntry>& Items() const noexcept { return items_; }
    // `catalogSource` is the repository the item was downloaded from. A custom
    // repository uses its own HTTP origin, which the official URL policy would
    // reject; validating against the same origin keeps registration consistent
    // with the download that produced the file. Empty means the official CDN.
    LibraryResult RegisterDownload(const CatalogItem& item, const std::string& path,
        const std::string& catalogSource = {}) noexcept;
    void SetProtectedResolver(ProtectedResolver resolver) noexcept;
    const std::string& Root() const noexcept { return root_; }
    // True after loading a backup, until a primary load or save succeeds.
    bool Recovered() const noexcept { return recovered_; }

private:
    std::string root_;
    std::vector<LibraryEntry> items_;
    ProtectedResolver protectedResolver_;
    bool recovered_ = false;
};

} // namespace sillune::wallpaper
