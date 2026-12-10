#pragma once

#include <optional>
#include <string>

namespace sillune::platform::windows {

// Builds the file:/// URL for an absolute local page path. Every byte outside
// the RFC 3986 path set is percent-encoded, so spaces, '#', '?' and non-ASCII
// folder names cannot turn into a query, fragment or a different file.
// Relative paths, UNC paths and paths with a second colon (NTFS stream) are
// rejected.
std::optional<std::wstring> WebWallpaperFileUrl(const std::wstring& absolutePath);

// Decodes a file: URI back to its normalised local path. Query and fragment are
// dropped; every other scheme yields nullopt.
std::optional<std::wstring> WebWallpaperFilePath(const std::wstring& uri);

// True for about:blank and for file: URIs whose normalised path stays inside
// the imported wallpaper folder (case-insensitive, folder-boundary aware).
// Subresources are not navigations and stay unrestricted, so a page may still
// read its own local assets and the loopback collector it is designed for.
bool WebWallpaperNavigationAllowed(const std::wstring& uri, const std::wstring& entryDirectory);

}  // namespace sillune::platform::windows
