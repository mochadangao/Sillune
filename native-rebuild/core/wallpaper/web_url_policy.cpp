#include "core/wallpaper/web_url_policy.h"

#include <cctype>
#include <cstdint>
#include <string_view>
#include <utility>

namespace sillune::wallpaper {
namespace {

struct UrlParts {
    std::string scheme;
    std::string host;      // Lower-case host, IPv6 literals keep their brackets.
    std::string hostPort;  // Canonical host plus an explicit non-default port.
    std::string path;
    bool ok = false;
};

constexpr std::size_t kMaxTitleLength = 512;

char AsciiLower(char character) {
    return character >= 'A' && character <= 'Z'
        ? static_cast<char>(character - 'A' + 'a') : character;
}

std::string LowerAscii(std::string value) {
    for (char& character : value) character = AsciiLower(character);
    return value;
}

bool EqualsIgnoreCase(std::string_view value, std::string_view expected) {
    if (value.size() != expected.size()) return false;
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (AsciiLower(value[index]) != AsciiLower(expected[index])) return false;
    }
    return true;
}

bool ParsePort(std::string_view port, unsigned& value) {
    if (port.empty() || port.size() > 5) return false;
    unsigned parsed = 0;
    for (char character : port) {
        if (character < '0' || character > '9') return false;
        parsed = parsed * 10 + static_cast<unsigned>(character - '0');
    }
    if (parsed == 0 || parsed > 65535) return false;
    value = parsed;
    return true;
}

bool ParseIpv6Host(std::string_view host) {
    // The caller has already stripped the surrounding brackets. Accept only
    // hexadecimal digits, ':' and '.' so zone identifiers and host names cannot
    // masquerade as a literal.
    bool hasHex = false;
    bool hasColon = false;
    for (char character : host) {
        if (std::isxdigit(static_cast<unsigned char>(character))) hasHex = true;
        else if (character == ':') hasColon = true;
        else if (character != '.') return false;
    }
    return hasHex && hasColon;
}

bool ParseHostName(std::string_view host) {
    if (host.empty() || host.front() == '.' || host.back() == '.') return false;
    bool hasAlnum = false;
    bool previousDot = false;
    for (char character : host) {
        if (character == '.') {
            if (previousDot) return false;
            previousDot = true;
            continue;
        }
        previousDot = false;
        const bool alnum = std::isalnum(static_cast<unsigned char>(character)) != 0;
        if (alnum) hasAlnum = true;
        else if (character != '-') return false;
    }
    return hasAlnum;
}

bool ParseUrl(std::string_view value, UrlParts& parts) noexcept {
    try {
        if (value.empty() || value.size() > kMaxWebWallpaperUrlLength) return false;
        for (char raw : value) {
            const auto character = static_cast<unsigned char>(raw);
            if (character <= 0x20 || character > 0x7e || character == '\\') return false;
        }
        std::string scheme;
        std::size_t authorityStart = 0;
        if (value.size() > 7 && EqualsIgnoreCase(value.substr(0, 7), "http://")) {
            scheme = "http";
            authorityStart = 7;
        } else if (value.size() > 8 && EqualsIgnoreCase(value.substr(0, 8), "https://")) {
            scheme = "https";
            authorityStart = 8;
        } else {
            return false;
        }
        const auto authorityEnd = value.find_first_of("/?#", authorityStart);
        const auto authority = value.substr(authorityStart,
            authorityEnd == std::string_view::npos ? std::string_view::npos
                                                   : authorityEnd - authorityStart);
        if (authority.empty() || authority.find('@') != std::string_view::npos) return false;

        std::string host;
        std::string port;
        bool hasPort = false;
        if (authority.front() == '[') {
            const auto closing = authority.find(']');
            if (closing == std::string_view::npos || !ParseIpv6Host(authority.substr(1, closing - 1)))
                return false;
            host = "[" + LowerAscii(std::string(authority.substr(1, closing - 1))) + "]";
            if (closing + 1 < authority.size()) {
                if (authority[closing + 1] != ':') return false;
                port = std::string(authority.substr(closing + 2));
                hasPort = true;
            }
        } else {
            const auto colon = authority.find(':');
            if (colon != std::string_view::npos) {
                if (authority.find(':', colon + 1) != std::string_view::npos) return false;
                host = std::string(authority.substr(0, colon));
                port = std::string(authority.substr(colon + 1));
                hasPort = true;
            } else {
                host = std::string(authority);
            }
            if (!ParseHostName(host)) return false;
            host = LowerAscii(std::move(host));
        }

        unsigned portNumber = 0;
        if (hasPort) {
            if (!ParsePort(port, portNumber)) return false;
            const unsigned defaultPort = scheme == "https" ? 443u : 80u;
            if (portNumber == defaultPort) hasPort = false;
        }
        parts.scheme = std::move(scheme);
        parts.host = host;
        parts.hostPort = host;
        if (hasPort) parts.hostPort += ":" + std::to_string(portNumber);
        if (authorityEnd != std::string_view::npos && value[authorityEnd] == '/') {
            const auto pathEnd = value.find_first_of("?#", authorityEnd);
            parts.path = std::string(value.substr(authorityEnd,
                pathEnd == std::string_view::npos ? std::string_view::npos : pathEnd - authorityEnd));
        }
        parts.ok = true;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

bool IsValidWebWallpaperUrl(const std::string& url) noexcept {
    UrlParts parts;
    return ParseUrl(url, parts);
}

std::string WebWallpaperUrlOrigin(const std::string& url) noexcept {
    try {
        UrlParts parts;
        if (!ParseUrl(url, parts)) return {};
        return parts.scheme + "://" + parts.hostPort;
    } catch (...) {
        return {};
    }
}

bool WebWallpaperUrlNavigationAllowed(const std::string& targetUrl,
    const std::string& entryOrigin) noexcept {
    try {
        if (EqualsIgnoreCase(targetUrl, "about:blank")) return true;
        UrlParts target;
        UrlParts entry;
        if (!ParseUrl(targetUrl, target) || !ParseUrl(entryOrigin, entry)) return false;
        if (target.scheme == entry.scheme && target.hostPort == entry.hostPort) return true;
        // Sites commonly redirect http://host to https://host with the same
        // default or explicit port. Only the scheme may change.
        return entry.scheme == "http" && target.scheme == "https" &&
            target.hostPort == entry.hostPort;
    } catch (...) {
        return false;
    }
}

std::string WebWallpaperUrlTitle(const std::string& url) noexcept {
    try {
        UrlParts parts;
        if (!ParseUrl(url, parts)) return {};
        std::string title = parts.hostPort;
        if (!parts.path.empty() && parts.path != "/") title += parts.path;
        if (title.size() > kMaxTitleLength) title.resize(kMaxTitleLength);
        return title;
    } catch (...) {
        return {};
    }
}

} // namespace sillune::wallpaper
