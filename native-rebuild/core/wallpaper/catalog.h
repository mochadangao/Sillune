#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sillune::wallpaper {

// Web wallpapers are local folders with an index.html entry point. Official
// catalogs still derive Image/Video only from media extensions.
enum class MediaKind { Image, Video, Web };

struct CatalogItem {
    std::string id;
    std::string title;
    MediaKind kind = MediaKind::Image;
    std::string thumbnailUrl;
    std::string mediaUrl;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t sizeBytes = 0;
    std::string sha256;
    // Card thumbnails stay lightweight; home/detail covers use this separate
    // optional source. Old manifests and version-one caches omit both fields.
    std::string heroThumbnailUrl = {};
    std::optional<std::uint32_t> homeOrder = {};
    // Optional short low-bitrate clip for previewing a video that is not
    // downloaded yet; the full file is only fetched when the user downloads it.
    std::string previewUrl = {};
};

struct CatalogResult {
    std::vector<CatalogItem> items;
    std::string error;
    // FetchCatalog marks a collection only after its whole response validates.
    // A successful empty collection is distinct from a failed refresh.
    bool imageCatalogLoaded = false;
    bool videoCatalogLoaded = false;
};

inline constexpr std::uint64_t kMaxWallpaperBytes = 1024ull * 1024ull * 1024ull;
inline constexpr std::size_t kMaxCatalogBytes = 32u * 1024u * 1024u;
inline constexpr std::size_t kMaxLibraryItems = 20000u;
// Every wallpaper request goes through the CDN; the client never reads the
// COS bucket directly, so COS only serves CDN origin pulls.
inline constexpr const char* kOfficialCatalogUrl =
    "https://static.lumedesktop.com/lume/wallpapers/official/manifest.json";
inline constexpr const char* kStaticCatalogUrl =
    "https://static.lumedesktop.com/lume/wallpapers/static/manifest.json";

// URL policy for one catalog source. `base` is the configured repository root
// (scheme + host + optional path, no trailing slash); empty selects the CDN.
// `manifestDirectory` is the directory URL of the manifest being parsed, used
// to resolve relative entries; empty rejects relative entries (cache snapshots
// always contain absolute URLs).
struct CatalogOrigin {
    std::string base;
    std::string manifestDirectory;
};

// Accepts an absolute URL under the configured origin, or a path relative to
// the manifest directory. Returns empty when the value is rejected.
std::string ResolveCatalogUrl(const std::string& value, const CatalogOrigin& origin) noexcept;
// Normalizes a repository root typed in Settings; empty for "use the CDN".
// An invalid value also returns empty, so callers validate before saving.
std::string NormalizeCatalogSource(const std::string& value) noexcept;
// Empty means rejected. Only the original CDN's legacy HTTP is upgraded, and
// COS bucket URLs are rewritten to the CDN host.
std::string NormalizeOfficialUrl(const std::string& value) noexcept;
std::string MediaExtension(const CatalogItem& item) noexcept;
CatalogResult ParseCatalog(const std::string& json) noexcept;
CatalogResult ParseCatalog(const std::string& json, const CatalogOrigin& origin) noexcept;
// Apply only to fully validated official listings, never to the local library.
void ApplyOfficialCatalogPolicy(std::vector<CatalogItem>& items);

struct CatalogCacheStatus {
    bool ok = false;
    bool found = false;
    std::string error;
};

// Serialized by the owning wallpaper actor. Contains only official metadata.
// Save replaces successful collections independently and preserves failed ones.
// Load/Save leave the current snapshot intact on invalid data or an I/O error.
class CatalogCache final {
public:
    // `sourceBase` marks the cache with the repository it came from; loading a
    // cache written for another source reports "not found" instead.
    explicit CatalogCache(std::string root, std::string sourceBase = {});
    CatalogCacheStatus Load() noexcept;
    CatalogCacheStatus Save(const CatalogResult& refreshed) noexcept;
    const std::vector<CatalogItem>& Items() const noexcept { return items_; }
    bool HasImageCatalog() const noexcept { return imageCatalogLoaded_; }
    bool HasVideoCatalog() const noexcept { return videoCatalogLoaded_; }
private:
    std::string root_;
    std::string sourceBase_;
    std::vector<CatalogItem> items_;
    bool imageCatalogLoaded_ = false;
    bool videoCatalogLoaded_ = false;
};

} // namespace sillune::wallpaper
