#pragma once
#include "core/account/ports.h"
#include <filesystem>
#include <mutex>
namespace sillune::platform::windows::account {
class DpapiCredentials final : public sillune::account::ICredentials {
public:
    explicit DpapiCredentials(std::string directory);
    std::optional<sillune::account::Credentials> Load() override;
    void Save(const sillune::account::Credentials&) override;
    void Clear() override;
    std::string DeviceId() override;
    void ReserveWallpaperDownload(std::int64_t day, std::string_view subject, unsigned limit) override;
    void ReleaseWallpaperDownload(std::int64_t day, std::string_view subject) override;
private:
    void ChangeWallpaperQuota(std::int64_t day, std::string_view subject, unsigned limit, bool release);
    sillune::account::Bytes Protect(std::string_view, bool decrypt);
    std::optional<std::string> Read(const std::filesystem::path&);
    void AtomicWrite(const std::filesystem::path&, std::string_view);
    std::filesystem::path root_;
    sillune::account::Bytes entropy_;
    // Entropy the official Lume build used. A Lume data folder is moved into
    // %LOCALAPPDATA%\Sillune on upgrade, so files it wrote must stay readable
    // until the next Save rewrites them with entropy_.
    sillune::account::Bytes legacyEntropy_;
    std::mutex mutex_;
};
}
