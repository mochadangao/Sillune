#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

#include "platform/windows/wallpaper/asset_proxy.h"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
void Expect(bool value, const char* reason) {
    if (!value) {
        std::cerr << "FAIL: " << reason << '\n';
        std::exit(1);
    }
}

// Minimal origin that answers the next accepted connection with one fixture
// response and records the request headers for assertion.
class Origin {
public:
    explicit Origin(std::string response)
        : listener_(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)), response_(std::move(response)) {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        Expect(listener_ != INVALID_SOCKET &&
            bind(listener_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
            listen(listener_, 5) == 0, "create isolated proxy origin");
        int length = sizeof(address);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length);
        port_ = ntohs(address.sin_port);
        worker_ = std::thread([this] {
            while (!stopped_) {
                const SOCKET client = accept(listener_, nullptr, nullptr);
                if (client == INVALID_SOCKET) break;
                char buffer[4096];
                DWORD timeout = 3000;
                setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
                    reinterpret_cast<const char*>(&timeout), sizeof(timeout));
                const int got = recv(client, buffer, sizeof(buffer), 0);
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    headers_.emplace_back(buffer, got > 0 ? static_cast<std::size_t>(got) : 0);
                }
                const auto sent = send(client, response_.data(), static_cast<int>(response_.size()), 0);
                static_cast<void>(sent);
                shutdown(client, SD_BOTH);
                closesocket(client);
            }
        });
    }
    ~Origin() {
        stopped_ = true;
        shutdown(listener_, SD_BOTH);
        closesocket(listener_);
        if (worker_.joinable()) worker_.join();
    }
    Origin(const Origin&) = delete;
    Origin& operator=(const Origin&) = delete;
    unsigned short Port() const { return port_; }
    std::vector<std::string> Headers() {
        std::lock_guard<std::mutex> lock(mutex_);
        return headers_;
    }
private:
    SOCKET listener_ = INVALID_SOCKET;
    unsigned short port_ = 0;
    std::string response_;
    std::atomic<bool> stopped_{false};
    std::mutex mutex_;
    std::vector<std::string> headers_;
    std::thread worker_;
};

std::string HttpGet(unsigned short port, const std::string& target, bool range) {
    const SOCKET client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Expect(client != INVALID_SOCKET, "create proxy client");
    DWORD timeout = 5000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO,
        reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    Expect(connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
        "connect to asset proxy");
    std::string request = "GET " + target + " HTTP/1.1\r\nHost: 127.0.0.1\r\n" +
        (range ? std::string("Range: bytes=0-2\r\n") : std::string{}) + "Connection: close\r\n\r\n";
    Expect(send(client, request.data(), static_cast<int>(request.size()), 0) ==
        static_cast<int>(request.size()), "send proxy request");
    std::string response;
    char buffer[4096];
    for (;;) {
        const int got = recv(client, buffer, sizeof(buffer), 0);
        if (got <= 0) break;
        response.append(buffer, static_cast<std::size_t>(got));
    }
    shutdown(client, SD_BOTH);
    closesocket(client);
    return response;
}

unsigned short ProxyPort(const std::string& proxyUrl) {
    const auto scheme = proxyUrl.find("://");
    const auto colon = proxyUrl.find(':', scheme + 3);
    const auto slash = proxyUrl.find('/', colon + 1);
    return static_cast<unsigned short>(
        std::stoi(proxyUrl.substr(colon + 1, slash == std::string::npos ? std::string::npos : slash - colon - 1)));
}

void Mapping(const unsigned short originPort) {
    const std::string base = "http://127.0.0.1:" + std::to_string(originPort) + "/sillune";
    sillune::platform::windows::WallpaperAssetProxy proxy(base);
    Expect(proxy.Start(), "proxy binds an ephemeral loopback port");
    const std::string remote = base + "/official/images/a.jpg";
    const std::string local = proxy.Map(remote);
    Expect(local.rfind("http://127.0.0.1:", 0) == 0 && local.find("/sillune/official/images/a.jpg") != std::string::npos,
        "same-origin media maps to the loopback proxy");
    Expect(proxy.Map("http://127.0.0.1:9/sillune/official/images/a.jpg") ==
        "http://127.0.0.1:9/sillune/official/images/a.jpg", "foreign origin is not proxied");
    const std::string outside = "http://127.0.0.1:" + std::to_string(originPort) + "/other/a.jpg";
    Expect(proxy.Map(outside) == outside, "path outside the repository base is not proxied");
    Expect(proxy.Map(base + "/../secret") == base + "/../secret", "dot segments are not proxied");
    proxy.Stop();
    Expect(proxy.Map(remote) == remote, "stopped proxy leaves display URLs untouched");
}

void Forwarding() {
    Origin origin("HTTP/1.1 206 Partial Content\r\nContent-Type: image/jpeg\r\n"
        "Content-Range: bytes 0-2/3\r\nContent-Length: 3\r\nConnection: close\r\n\r\nabc");
    const std::string base = "http://127.0.0.1:" + std::to_string(origin.Port()) + "/sillune";
    sillune::platform::windows::WallpaperAssetProxy proxy(base);
    Expect(proxy.Start(), "proxy starts against the fixture origin");
    const std::string mapped = proxy.Map(base + "/official/images/a.jpg");
    const auto port = ProxyPort(mapped);
    const auto path = mapped.substr(mapped.find('/', mapped.find("://") + 3));
    const std::string response = HttpGet(port, path, true);
    Expect(response.rfind("HTTP/1.1 206", 0) == 0, "proxy forwards the origin status");
    Expect(response.find("Content-Range: bytes 0-2/3\r\n") != std::string::npos,
        "proxy forwards Content-Range");
    Expect(response.size() >= 3 && response.compare(response.size() - 3, 3, "abc") == 0,
        "proxy streams the media body");
    const auto headers = origin.Headers();
    Expect(headers.size() == 1 && headers[0].find("GET /sillune/official/images/a.jpg HTTP/1.1") != std::string::npos,
        "origin receives the repository path");
    Expect(headers[0].find("Range: bytes=0-2") != std::string::npos, "origin receives the Range request");
    const std::string denied = HttpGet(port, "/sillune/../secret", false);
    Expect(denied.rfind("HTTP/1.1 404", 0) == 0, "traversal is rejected before forwarding");
    Expect(origin.Headers().size() == 1, "rejected traversal never reaches the origin");
    proxy.Stop();
}
}

int main() {
    WSADATA data{};
    Expect(WSAStartup(MAKEWORD(2, 2), &data) == 0, "initialize proxy test sockets");
    {
        Origin origin("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        Mapping(origin.Port());
    }
    Forwarding();
    WSACleanup();
    std::cout << "wallpaper asset proxy tests passed\n";
    return 0;
}
