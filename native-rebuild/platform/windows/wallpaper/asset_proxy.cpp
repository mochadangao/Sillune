#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

#include "platform/windows/wallpaper/asset_proxy.h"
#include "core/wallpaper/catalog.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace sillune::platform::windows {
namespace {
constexpr std::size_t kMaxRequestBytes = 16 * 1024;
constexpr std::size_t kMaxTargetBytes = 4096;
constexpr std::size_t kMaxClients = 16;
constexpr int kIoTimeoutMilliseconds = 5000;
constexpr int kReceiveTimeoutMilliseconds = 10000;

std::string Lower(std::string value) {
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return value;
}

std::wstring Wide(const std::string& value) {
    if (value.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), size);
    return result;
}

std::string Narrow(const std::wstring& value) {
    if (value.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
        nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
        result.data(), size, nullptr, nullptr);
    return result;
}

bool SendAll(SOCKET socket, const char* data, std::size_t count, const std::atomic<bool>& stopping) {
    while (count && !stopping) {
        const int sent = send(socket, data,
            static_cast<int>(std::min<std::size_t>(count, 64 * 1024)), 0);
        if (sent <= 0) return false;
        data += sent;
        count -= static_cast<std::size_t>(sent);
    }
    return count == 0;
}

bool HasUnsafeChar(std::string_view value) {
    for (const unsigned char ch : value) {
        if (ch < 32 || ch == 127 || ch == '\\' || ch == '#') return true;
    }
    return false;
}

struct HttpUrl {
    bool ok = false;
    bool secure = false;
    std::string scheme;
    std::string host;
    unsigned port = 0;
    std::string path;
    std::string query;
};

bool ParseHttpUrl(const std::string& value, HttpUrl& url) {
    if (value.empty() || value.size() > kMaxTargetBytes || HasUnsafeChar(value)) return false;
    const auto schemeEnd = value.find("://");
    if (schemeEnd == std::string::npos) return false;
    url.scheme = Lower(value.substr(0, schemeEnd));
    if (url.scheme != "http" && url.scheme != "https") return false;
    url.secure = url.scheme == "https";
    url.port = url.secure ? 443u : 80u;
    const auto authorityStart = schemeEnd + 3;
    const auto pathStart = value.find_first_of("/?", authorityStart);
    const auto authority = value.substr(authorityStart,
        pathStart == std::string::npos ? std::string::npos : pathStart - authorityStart);
    if (authority.empty() || authority.find('@') != std::string::npos ||
        authority.find('[') != std::string::npos || authority.find(']') != std::string::npos) return false;
    url.host = authority;
    const auto colon = authority.rfind(':');
    if (colon != std::string::npos) {
        url.host = authority.substr(0, colon);
        const auto number = authority.substr(colon + 1);
        if (number.empty() || number.size() > 5) return false;
        unsigned port = 0;
        for (const char ch : number) {
            if (ch < '0' || ch > '9') return false;
            port = port * 10 + static_cast<unsigned>(ch - '0');
        }
        if (!port || port > 65535) return false;
        url.port = port;
    }
    if (url.host.empty()) return false;
    for (const unsigned char ch : url.host) {
        if (ch <= 32 || ch == 127 || ch == '/' || ch == '\\' || ch == '?' || ch == '#') return false;
    }
    url.host = Lower(url.host);
    std::string target = pathStart == std::string::npos ? "/" : value.substr(pathStart);
    const auto query = target.find('?');
    if (query != std::string::npos) {
        url.query = target.substr(query + 1);
        target.resize(query);
        if (url.query.find('#') != std::string::npos) return false;
    }
    if (target.empty() || target.front() != '/') return false;
    for (std::size_t start = 0; start <= target.size();) {
        const auto end = target.find('/', start);
        const auto segment = target.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (segment == "." || segment == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    url.path = std::move(target);
    url.ok = true;
    return true;
}

bool PathWithinBase(const std::string& path, const std::string& basePath) {
    if (basePath.empty()) return true;
    if (path.compare(0, basePath.size(), basePath) != 0) return false;
    return path.size() == basePath.size() || path[basePath.size()] == '/';
}

bool QueryHeader(HINTERNET request, DWORD query, LPCWSTR name, std::string& value) {
    DWORD size = 0;
    WinHttpQueryHeaders(request, query, name, WINHTTP_NO_OUTPUT_BUFFER, &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size < sizeof(wchar_t)) return false;
    std::wstring buffer(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(request, query, name, buffer.data(), &size, WINHTTP_NO_HEADER_INDEX)) return false;
    buffer.resize(size / sizeof(wchar_t));
    while (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
    value = Narrow(buffer);
    return !value.empty() && value.find_first_of("\r\n") == std::string::npos;
}
} // namespace

struct WallpaperAssetProxy::Impl {
    struct Client {
        SOCKET socket = INVALID_SOCKET;
        std::atomic<bool> done{false};
        std::thread thread;
        std::mutex activeMutex;
        HINTERNET activeRequest = nullptr;
        bool aborted = false;

        bool Track(HINTERNET request) {
            std::lock_guard<std::mutex> lock(activeMutex);
            if (aborted) return false;
            activeRequest = request;
            return true;
        }
        // Returns true when the caller still owns the request handle and must
        // close it; false when Stop already closed it.
        bool Untrack(HINTERNET& request) {
            std::lock_guard<std::mutex> lock(activeMutex);
            request = activeRequest;
            activeRequest = nullptr;
            return !aborted;
        }
        void Abort() {
            shutdown(socket, SD_BOTH);
            std::lock_guard<std::mutex> lock(activeMutex);
            aborted = true;
            if (activeRequest) {
                WinHttpCloseHandle(activeRequest);
                activeRequest = nullptr;
            }
        }
    };

    explicit Impl(std::string sourceBase) : sourceBase(std::move(sourceBase)) {
        HttpUrl url;
        if (!ParseHttpUrl(this->sourceBase, url) || !url.query.empty()) return;
        valid = true;
        secure = url.secure;
        scheme = std::move(url.scheme);
        host = std::move(url.host);
        port = url.port;
        basePath = std::move(url.path);
        while (basePath.size() > 1 && basePath.back() == '/') basePath.pop_back();
        if (basePath == "/") basePath.clear();
    }
    ~Impl() { Stop(); }

    bool Start() {
        std::lock_guard<std::mutex> lock(lifecycleMutex);
        if (started) return true;
        if (!valid) return false;
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
        winsock = true;
        stopping = false;
        const SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (socket == INVALID_SOCKET) { WSACleanup(); winsock = false; return false; }
        BOOL exclusive = TRUE;
        setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
            reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof(address);
        u_long nonblocking = 1;
        if (bind(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
            listen(socket, 16) != 0 ||
            ioctlsocket(socket, FIONBIO, &nonblocking) != 0 ||
            getsockname(socket, reinterpret_cast<sockaddr*>(&address), &size) != 0) {
            closesocket(socket);
            WSACleanup();
            winsock = false;
            return false;
        }
        listener = socket;
        origin = "http://127.0.0.1:" + std::to_string(ntohs(address.sin_port));
        try {
            acceptor = std::thread([this] { Accept(); });
        } catch (...) {
            listener = INVALID_SOCKET;
            closesocket(socket);
            origin.clear();
            WSACleanup();
            winsock = false;
            return false;
        }
        started = true;
        return true;
    }

    void Stop() {
        std::lock_guard<std::mutex> lifecycle(lifecycleMutex);
        if (!started && listener == INVALID_SOCKET) return;
        stopping = true;
        const SOCKET socket = listener;
        if (socket != INVALID_SOCKET) shutdown(socket, SD_BOTH);
        if (acceptor.joinable()) acceptor.join();
        listener = INVALID_SOCKET;
        if (socket != INVALID_SOCKET) closesocket(socket);
        std::vector<std::unique_ptr<Client>> owned;
        {
            std::lock_guard<std::mutex> lock(mutex);
            owned = std::move(clients);
        }
        for (const auto& client : owned) client->Abort();
        for (const auto& client : owned) {
            if (client->thread.joinable()) client->thread.join();
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            origin.clear();
        }
        started = false;
        if (winsock) {
            WSACleanup();
            winsock = false;
        }
    }

    bool Started() const {
        std::lock_guard<std::mutex> lock(mutex);
        return started;
    }

    std::string Map(const std::string& remoteUrl) const {
        HttpUrl url;
        const auto resolved = sillune::wallpaper::ResolveCatalogUrl(
            remoteUrl, sillune::wallpaper::CatalogOrigin{sourceBase, {}});
        if (resolved.empty() || !ParseHttpUrl(remoteUrl, url)) return remoteUrl;
        if (url.scheme != scheme || url.host != host || url.port != port) return remoteUrl;
        if (!PathWithinBase(url.path, basePath)) return remoteUrl;
        std::lock_guard<std::mutex> lock(mutex);
        if (!started || origin.empty()) return remoteUrl;
        std::string result = origin + url.path;
        if (!url.query.empty()) result += "?" + url.query;
        return result;
    }

    void Accept() {
        while (!stopping) {
            sockaddr_in peer{};
            int length = sizeof(peer);
            const SOCKET socket = accept(listener, reinterpret_cast<sockaddr*>(&peer), &length);
            if (socket == INVALID_SOCKET) {
                if (stopping) break;
                Sleep(5);
                continue;
            }
            auto client = std::make_unique<Client>();
            client->socket = socket;
            Client* raw = client.get();
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (stopping || clients.size() >= kMaxClients) {
                    closesocket(socket);
                    continue;
                }
                clients.push_back(std::move(client));
            }
            try {
                raw->thread = std::thread([this, raw] {
                    Serve(*raw);
                    raw->done = true;
                });
            } catch (...) {
                std::lock_guard<std::mutex> lock(mutex);
                for (auto it = clients.begin(); it != clients.end(); ++it) {
                    if (it->get() == raw) { clients.erase(it); break; }
                }
                raw->Abort();
            }
            Reap();
        }
    }

    void Reap() {
        std::vector<std::unique_ptr<Client>> finished;
        {
            std::lock_guard<std::mutex> lock(mutex);
            for (auto it = clients.begin(); it != clients.end();) {
                if ((*it)->done) { finished.push_back(std::move(*it)); it = clients.erase(it); }
                else ++it;
            }
        }
        for (const auto& client : finished) {
            if (client->thread.joinable()) client->thread.join();
        }
    }

    void Serve(Client& client) {
        DWORD timeout = kIoTimeoutMilliseconds;
        setsockopt(client.socket, SOL_SOCKET, SO_RCVTIMEO,
            reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        std::string request;
        char buffer[2048];
        while (request.size() < kMaxRequestBytes && !stopping) {
            const int got = recv(client.socket, buffer, sizeof(buffer), 0);
            if (got <= 0) return;
            request.append(buffer, static_cast<std::size_t>(got));
            if (request.find("\r\n\r\n") != std::string::npos) break;
        }
        const auto headerEnd = request.find("\r\n\r\n");
        if (headerEnd == std::string::npos) { Reply(client.socket, "400 Bad Request"); return; }
        const auto firstEnd = request.find("\r\n");
        const auto first = request.substr(0, firstEnd);
        const auto methodEnd = first.find(' ');
        if (methodEnd == std::string::npos) { Reply(client.socket, "400 Bad Request"); return; }
        const auto targetEnd = first.find(' ', methodEnd + 1);
        if (targetEnd == std::string::npos) { Reply(client.socket, "400 Bad Request"); return; }
        const std::string method = first.substr(0, methodEnd);
        const std::string target = first.substr(methodEnd + 1, targetEnd - methodEnd - 1);
        if (method != "GET" && method != "HEAD") { Reply(client.socket, "405 Method Not Allowed"); return; }
        HttpUrl url;
        const std::string absolute = scheme + "://" + host +
            (port == (secure ? 443u : 80u) ? std::string{} : ":" + std::to_string(port)) + target;
        // Reuse the catalog URL policy so encoded traversal and foreign
        // origins are rejected exactly like manifest media.
        if (target.size() > kMaxTargetBytes ||
            sillune::wallpaper::ResolveCatalogUrl(
                absolute, sillune::wallpaper::CatalogOrigin{sourceBase, {}}).empty() ||
            !ParseHttpUrl(absolute, url) || !PathWithinBase(url.path, basePath)) {
            Reply(client.socket, "404 Not Found");
            return;
        }
        std::string range;
        std::size_t start = firstEnd + 2;
        while (start < headerEnd) {
            const auto end = request.find("\r\n", start);
            if (end == std::string::npos || end > headerEnd) break;
            const auto line = request.substr(start, end - start);
            const auto colon = line.find(':');
            if (colon != std::string::npos && Lower(line.substr(0, colon)) == "range") {
                range = line.substr(colon + 1);
                range.erase(0, range.find_first_not_of(" \t"));
                range.erase(range.find_last_not_of(" \t") + 1);
                if (range.find(',') != std::string::npos ||
                    range.compare(0, 6, "bytes=") != 0) range.clear();
            }
            start = end + 2;
        }
        Forward(client, method, target, range);
    }

    void Forward(Client& client, const std::string& method, const std::string& target,
        const std::string& range) {
        const auto wideHost = Wide(host);
        const auto wideTarget = Wide(target);
        if (wideHost.empty() || wideTarget.empty()) { Reply(client.socket, "502 Bad Gateway"); return; }
        const HINTERNET session = WinHttpOpen(L"Sillune/1.1.10 (wallpaper asset proxy)",
            WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) { Reply(client.socket, "502 Bad Gateway"); return; }
        WinHttpSetTimeouts(session, kIoTimeoutMilliseconds, kIoTimeoutMilliseconds,
            kReceiveTimeoutMilliseconds, kReceiveTimeoutMilliseconds);
        const HINTERNET connection = WinHttpConnect(session, wideHost.c_str(),
            static_cast<INTERNET_PORT>(port), 0);
        if (!connection) {
            WinHttpCloseHandle(session);
            Reply(client.socket, "502 Bad Gateway");
            return;
        }
        const HINTERNET request = WinHttpOpenRequest(connection, Wide(method).c_str(), wideTarget.c_str(),
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            secure ? WINHTTP_FLAG_SECURE : 0);
        if (!request) {
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            Reply(client.socket, "502 Bad Gateway");
            return;
        }
        if (!client.Track(request)) {
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            return;
        }
        std::wstring headers = L"Accept-Encoding: identity\r\n";
        if (!range.empty()) headers += L"Range: " + Wide(range) + L"\r\n";
        bool sent = WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1),
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != FALSE &&
            WinHttpReceiveResponse(request, nullptr) != FALSE;
        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        if (!sent || !WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
            HINTERNET owned = nullptr;
            const bool close = client.Untrack(owned);
            if (close && owned) WinHttpCloseHandle(owned);
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            Reply(client.socket, "502 Bad Gateway");
            return;
        }
        if (status != 200 && status != 206) {
            HINTERNET owned = nullptr;
            const bool close = client.Untrack(owned);
            if (close && owned) WinHttpCloseHandle(owned);
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            Reply(client.socket, "502 Bad Gateway");
            return;
        }
        std::string type = "application/octet-stream", length, contentRange, encoding;
        QueryHeader(request, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, type);
        QueryHeader(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length);
        QueryHeader(request, WINHTTP_QUERY_CUSTOM, L"Content-Range", contentRange);
        QueryHeader(request, WINHTTP_QUERY_CUSTOM, L"Content-Encoding", encoding);
        std::string reply = "HTTP/1.1 " + std::string(status == 206 ? "206 Partial Content" : "200 OK") +
            "\r\nConnection: close\r\nAccept-Ranges: bytes\r\nCache-Control: private, max-age=300\r\n" +
            "Access-Control-Allow-Origin: https://sillune.localhost\r\nVary: Origin\r\n" +
            "Content-Type: " + type + "\r\n";
        if (!length.empty()) reply += "Content-Length: " + length + "\r\n";
        if (!contentRange.empty()) reply += "Content-Range: " + contentRange + "\r\n";
        if (!encoding.empty()) reply += "Content-Encoding: " + encoding + "\r\n";
        reply += "\r\n";
        bool ok = SendAll(client.socket, reply.data(), reply.size(), stopping);
        if (ok && method != "HEAD") {
            std::vector<char> body(64 * 1024);
            while (!stopping) {
                DWORD read = 0;
                if (!WinHttpReadData(request, body.data(), static_cast<DWORD>(body.size()), &read) || !read) break;
                if (!SendAll(client.socket, body.data(), read, stopping)) { ok = false; break; }
            }
        }
        HINTERNET owned = nullptr;
        const bool close = client.Untrack(owned);
        if (close && owned) WinHttpCloseHandle(owned);
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);
    }

    void Reply(SOCKET socket, const char* status) {
        const std::string text = std::string("HTTP/1.1 ") + status +
            "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        SendAll(socket, text.data(), text.size(), stopping);
    }

    bool valid = false;
    bool secure = false;
    bool started = false;
    bool winsock = false;
    std::string sourceBase;
    std::string scheme;
    std::string host;
    unsigned port = 0;
    std::string basePath;
    SOCKET listener = INVALID_SOCKET;
    std::atomic<bool> stopping{false};
    std::string origin;
    mutable std::mutex mutex;
    std::mutex lifecycleMutex;
    std::vector<std::unique_ptr<Client>> clients;
    std::thread acceptor;
};

WallpaperAssetProxy::WallpaperAssetProxy(std::string sourceBase)
    : impl_(std::make_unique<Impl>(std::move(sourceBase))) {}
WallpaperAssetProxy::~WallpaperAssetProxy() = default;
bool WallpaperAssetProxy::Start() noexcept { return impl_->Start(); }
void WallpaperAssetProxy::Stop() noexcept { impl_->Stop(); }
bool WallpaperAssetProxy::Started() const noexcept { return impl_->Started(); }
std::string WallpaperAssetProxy::Map(const std::string& remoteUrl) const noexcept {
    try { return impl_->Map(remoteUrl); } catch (...) { return remoteUrl; }
}

} // namespace sillune::platform::windows
