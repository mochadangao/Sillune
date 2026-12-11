#pragma once
#include "core/music/music_provider_account.h"
#include <cstdint>
#include <filesystem>
#include <functional>

namespace sillune::platform::windows {
bool FoliaRuntimeAvailable(const std::filesystem::path& executableDirectory,
    const std::filesystem::path& accountsRoot) noexcept;
// Blocking worker operation. Public errors are cancelled, network, timeout,
// invalid-response, storage or unavailable. Never opens a window or retries.
// `packageSource` is the configured wallpaper repository root (for example
// http://10.0.0.5:9099/sillune); the archive is then read from its
// static/package directory. Empty uses the address named by the descriptor.
std::filesystem::path EnsureFoliaRuntime(const std::filesystem::path& executableDirectory,
    const std::filesystem::path& accountsRoot, const music::auth::Cancelled& cancelled,
    const std::function<void(std::string_view)>& phase = {}, const std::string& packageSource = {});
// The wallpaper player is delivered on demand through the same descriptor and
// inventory contract as the music runtime. `cacheRoot` is the user-data
// directory; the verified tree is kept in <cacheRoot>/wallpaper-runtime/<id>.
// `executableDirectory` still supplies wallpaper-runtime.json and, for older
// installs that bundled the player, the wallpaper-runtime directory.
// `progress` reports archive bytes (received, total) while downloading.
using RuntimeDownloadProgress = std::function<void(std::uint64_t, std::uint64_t)>;
std::filesystem::path EnsureWallpaperRuntime(const std::filesystem::path& executableDirectory,
    const std::filesystem::path& cacheRoot, const music::auth::Cancelled& cancelled,
    const std::function<void(std::string_view)>& phase = {}, const std::string& packageSource = {},
    const RuntimeDownloadProgress& progress = {});
bool WallpaperRuntimeAvailable(const std::filesystem::path& executableDirectory,
    const std::filesystem::path& cacheRoot) noexcept;
// WinUI framework packages the taskbar deploys only when the machine has no
// registered VCLibs/UI.Xaml of a sufficient version. `executableDirectory`
// supplies taskbar-frameworks.json; the verified appx tree is cached in
// <cacheRoot>/taskbar-frameworks/<id>.
std::filesystem::path EnsureTaskbarFrameworksRuntime(const std::filesystem::path& executableDirectory,
    const std::filesystem::path& cacheRoot, const music::auth::Cancelled& cancelled,
    const std::function<void(std::string_view)>& phase = {}, const std::string& packageSource = {});
bool TaskbarFrameworksRuntimeAvailable(const std::filesystem::path& executableDirectory,
    const std::filesystem::path& cacheRoot) noexcept;

#ifdef SILLUNE_FOLIA_DOWNLOAD_TESTING
using FoliaRuntimeTestSink = std::function<void(const void*, std::size_t)>;
using FoliaRuntimeTestTransport = std::function<void(const FoliaRuntimeTestSink&, const music::auth::Cancelled&)>;
std::filesystem::path EnsureFoliaRuntimeForTests(const std::filesystem::path& executableDirectory,
    const std::filesystem::path& accountsRoot, const music::auth::Cancelled& cancelled,
    const FoliaRuntimeTestTransport&, const std::function<void(std::string_view)>& phase = {});
#endif
}
