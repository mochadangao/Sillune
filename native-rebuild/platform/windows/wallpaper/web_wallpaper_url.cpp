#include "platform/windows/wallpaper/web_wallpaper_url.h"
#include "platform/windows/text_util.h"

#include <algorithm>
#include <cwctype>
#include <filesystem>

namespace sillune::platform::windows {
namespace {
namespace fs = std::filesystem;

constexpr wchar_t kFileUrlPrefix[] = L"file:///";
constexpr char kFileUrlPrefixBytes[] = "file:///";
constexpr std::size_t kFileUrlPrefixLength = 8;

int HexValue(wchar_t character) {
    if (character >= L'0' && character <= L'9') return character - L'0';
    if (character >= L'a' && character <= L'f') return character - L'a' + 10;
    if (character >= L'A' && character <= L'F') return character - L'A' + 10;
    return -1;
}

bool IsPathByte(unsigned char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
        (character >= '0' && character <= '9') || character == '-' || character == '.' ||
        character == '_' || character == '~' || character == ':' || character == '/';
}

std::wstring NormalisedFileUrlPath(const std::wstring& value) {
    if (value.empty() || value.find(L'\0') != std::wstring::npos) return {};
    std::wstring normalised;
    try {
        normalised = fs::path(value).lexically_normal().wstring();
    } catch (...) {
        return {};
    }
    if (normalised.size() < 3 || normalised[1] != L':' || !std::iswalpha(normalised[0]) ||
        (normalised[2] != L'\\' && normalised[2] != L'/')) return {};
    if (normalised.find(L':', 2) != std::wstring::npos) return {};
    return normalised;
}

std::optional<std::string> PercentDecode(const std::wstring& value) {
    std::string decoded;
    decoded.reserve(value.size());
    for (std::size_t index = 0; index < value.size(); ++index) {
        const auto character = value[index];
        if (character == L'%') {
            if (index + 2 >= value.size()) return {};
            const auto high = HexValue(value[index + 1]);
            const auto low = HexValue(value[index + 2]);
            if (high < 0 || low < 0) return {};
            const auto decodedByte = static_cast<unsigned char>((high << 4) | low);
            if (decodedByte == 0) return {};
            decoded.push_back(static_cast<char>(decodedByte));
            index += 2;
            continue;
        }
        if (character < 0x20 || character > 0x7e) return {};
        if (character == L'\\') return {};
        decoded.push_back(static_cast<char>(character));
    }
    return decoded;
}
}  // namespace

std::optional<std::wstring> WebWallpaperFileUrl(const std::wstring& absolutePath) {
    const auto path = NormalisedFileUrlPath(absolutePath);
    if (path.empty()) return {};
    const auto bytes = text::Utf8(path);
    if (bytes.empty()) return {};
    constexpr char kHex[] = "0123456789ABCDEF";
    std::string encoded(kFileUrlPrefixBytes);
    for (const auto raw : bytes) {
        const auto character = static_cast<unsigned char>(raw);
        const auto urlByte = character == '\\' ? static_cast<unsigned char>('/') : character;
        if (IsPathByte(urlByte)) {
            encoded.push_back(static_cast<char>(urlByte));
            continue;
        }
        encoded.push_back('%');
        encoded.push_back(kHex[(character >> 4) & 0x0f]);
        encoded.push_back(kHex[character & 0x0f]);
    }
    return text::Wide(encoded);
}

std::optional<std::wstring> WebWallpaperFilePath(const std::wstring& uri) {
    if (uri.size() <= kFileUrlPrefixLength ||
        _wcsnicmp(uri.c_str(), kFileUrlPrefix, kFileUrlPrefixLength) != 0) return {};
    std::wstring encoded = uri.substr(kFileUrlPrefixLength);
    const auto suffix = encoded.find_first_of(L"#?");
    if (suffix != std::wstring::npos) encoded.resize(suffix);
    if (encoded.empty()) return {};
    const auto bytes = PercentDecode(encoded);
    if (!bytes || bytes->empty()) return {};
    auto path = text::Wide(*bytes);
    if (path.empty()) return {};
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.size() < 3 || path[1] != L':' || !std::iswalpha(path[0]) || path[2] != L'\\')
        return {};
    if (path.find(L':', 2) != std::wstring::npos) return {};
    try {
        return fs::path(path).lexically_normal().wstring();
    } catch (...) {
        return {};
    }
}

bool WebWallpaperNavigationAllowed(const std::wstring& uri, const std::wstring& entryDirectory) {
    if (_wcsicmp(uri.c_str(), L"about:blank") == 0) return true;
    const auto path = WebWallpaperFilePath(uri);
    if (!path) return false;
    auto directory = NormalisedFileUrlPath(entryDirectory);
    if (directory.empty()) return false;
    if (directory.back() != L'\\') directory.push_back(L'\\');
    if (path->size() <= directory.size()) return false;
    return CompareStringOrdinal(path->c_str(), static_cast<int>(directory.size()),
                                directory.c_str(), static_cast<int>(directory.size()),
                                TRUE) == CSTR_EQUAL;
}

}  // namespace sillune::platform::windows
