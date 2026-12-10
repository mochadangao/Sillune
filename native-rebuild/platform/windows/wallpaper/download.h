#pragma once

#include "core/wallpaper/catalog.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace sillune::platform::windows::wallpaper {

struct DownloadProgress {
    std::uint64_t receivedBytes = 0;
    std::uint64_t totalBytes = 0;
    unsigned attempt = 0;
};

struct DownloadResult {
    bool ok = false;
    bool cancelled = false;
    std::string path;
    std::string error;
    std::uint64_t receivedBytes = 0;
};

// Native encryption owns its key and authenticated file format. Download feeds
// at most 64 KiB at a time; plaintext is never written to disk by this module.
class IProtectedDownloadWriter {
public:
    virtual ~IProtectedDownloadWriter() = default;
    virtual bool Append(const std::uint8_t* bytes, std::size_t size, std::string& error) noexcept = 0;
    virtual bool Finish(std::string& error) noexcept = 0;
};
using ProtectedWriterFactory = std::function<std::unique_ptr<IProtectedDownloadWriter>(
    const std::string& stagingPath, std::string& error)>;
using ProgressCallback = std::function<void(const DownloadProgress&)>;

struct DownloadOptions {
    ProtectedWriterFactory protectedWriter;
    // Explicit fixture-only escape hatch. Production callers leave this false.
    bool allowLoopbackForTests = false;
    // Configured repository root; empty keeps the official CDN policy. Kept
    // last so existing aggregate initialization stays source-compatible.
    std::string sourceBase;
};

struct CatalogFetchOptions {
    // Production callers use the fixed official endpoints and HTTPS policy.
    std::string videoUrl = sillune::wallpaper::kOfficialCatalogUrl;
    std::string imageUrl = sillune::wallpaper::kStaticCatalogUrl;
    bool allowLoopbackForTests = false;
    // Refresh short-preview metadata without fetching the much larger image catalog.
    bool videoOnly = false;
    // Configured repository root; empty keeps the official CDN policy.
    std::string sourceBase;
};

// Native authenticated cache v2. A per-library 32-byte key is protected using
// DPAPI CurrentUser in root/cache-key.bin. No legacy cache migration is attempted.
class EncryptedMediaReader final {
public:
    ~EncryptedMediaReader();
    EncryptedMediaReader(const EncryptedMediaReader&) = delete;
    EncryptedMediaReader& operator=(const EncryptedMediaReader&) = delete;
    static std::shared_ptr<EncryptedMediaReader> Open(const std::string& root,
        const std::string& path, std::string& error) noexcept;
    std::uint64_t Size() const noexcept;
    bool Read(std::uint64_t offset, char* buffer, std::size_t capacity,
        std::size_t& read) noexcept;
private:
    struct Impl;
    explicit EncryptedMediaReader(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
ProtectedWriterFactory MakeProtectedWriterFactory(const std::string& libraryRoot) noexcept;

// Blocking worker operations: never call on the UI thread. Every network
// operation polls cancellation and closes its request handle to abort promptly.
// The optional callback exposes a fully validated video collection before the
// larger image catalog is fetched; it runs on the caller's network worker.
using VideoCatalogReady = std::function<void(const sillune::wallpaper::CatalogResult&)>;
sillune::wallpaper::CatalogResult FetchCatalog(const std::atomic<bool>& cancel,
    const CatalogFetchOptions& options = {}, const VideoCatalogReady& videosReady = {}) noexcept;
DownloadResult Download(const sillune::wallpaper::CatalogItem& item, const std::string& destination,
    const std::atomic<bool>& cancel, const ProgressCallback& progress = {},
    const DownloadOptions& options = {}) noexcept;

} // namespace sillune::platform::windows::wallpaper
