#include "platform/windows/folia_runtime_download.h"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cwctype>
#include <map>
#include <mutex>
#include <set>
#include <vector>

#include "vendor/7z/7z.h"
#include "vendor/7z/7zAlloc.h"
#include "vendor/7z/7zCrc.h"

namespace sillune::platform::windows {
namespace {
namespace fs = std::filesystem;
using Json = music::auth::Json;
using Cancelled = music::auth::Cancelled;
using Clock = std::chrono::steady_clock;
using Sink = std::function<void(const void*, std::size_t)>;
using Transport = std::function<void(const Sink&, const Cancelled&)>;
constexpr std::uint64_t MaxArchive = 1024ULL * 1024 * 1024, MaxUnpacked = 2 * MaxArchive;
// Three runtimes share one downloader: the online music provider, the
// wallpaper player (mpv + its stream plugin) and the WinUI framework packages
// the taskbar needs only when the machine lacks them. Each keeps its own
// descriptor, archive name and target folder, so either can be delivered on
// demand.
struct Component {
    const wchar_t* descriptor;
    const wchar_t* archivePrefix;
    const wchar_t* folder;
    const wchar_t* const* required;
    bool bundleNeedsInventory;
};
constexpr const wchar_t* kMusicRequired[] = {L"SilluneMusicProviderHost.exe", L"main.cjs", nullptr};
constexpr const wchar_t* kWallpaperRequired[] = {
    L"mpv.exe", L"sillune-mpv-stream.dll", L"d3dcompiler_43.dll", nullptr};
// Both appx packages already carry their own compressed payload, so the
// installer omits them and the taskbar downloads them only when the machine has
// no registered framework package of a sufficient version.
constexpr const wchar_t* kTaskbarFrameworksRequired[] = {
    L"VCLibs.appx", L"Microsoft.UI.Xaml.2.8.appx", nullptr};
constexpr Component kMusic{L"music-runtime.json", L"SilluneMusicRuntime-", L"music-runtime", kMusicRequired, true};
constexpr Component kWallpaper{L"wallpaper-runtime.json", L"SilluneWallpaperRuntime-", L"wallpaper-runtime", kWallpaperRequired, false};
constexpr Component kTaskbarFrameworks{L"taskbar-frameworks.json", L"SilluneTaskbarFrameworks-", L"taskbar-frameworks", kTaskbarFrameworksRequired, false};
[[noreturn]] void Fail(const char* error) { throw std::runtime_error(error); }
void Require(bool value, const char* error = "invalid-response") { if (!value) Fail(error); }
void Check(const Cancelled& cancelled) { music::auth::CheckCancelled(cancelled); }
bool Hex(std::string_view value) { return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == value.npos; }
std::wstring Native(const fs::path& path) {
    auto value = path.wstring(); std::replace(value.begin(), value.end(), L'/', L'\\');
    return value.rfind(L"\\\\?\\", 0) == 0 ? value : L"\\\\?\\" + value;
}
struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE handle = INVALID_HANDLE_VALUE) : value(handle) {}
    ~Handle() { Close(); }
    Handle(const Handle&) = delete;
    void Close() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); value = INVALID_HANDLE_VALUE; }
};
struct Hash {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    Hash() {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0)
            BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    }
    ~Hash() { if (hash) BCryptDestroyHash(hash); if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0); }
    void Add(const void* data, std::size_t size) {
        Require(size <= MAXDWORD && hash && BCryptHashData(hash,
            static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), 0) >= 0, "storage");
    }
    std::string Finish() {
        std::array<UCHAR, 32> bytes{};
        Require(hash && BCryptFinishHash(hash, bytes.data(), static_cast<ULONG>(bytes.size()), 0) >= 0, "storage");
        std::string result;
        for (const auto byte : bytes) { result += "0123456789abcdef"[byte >> 4]; result += "0123456789abcdef"[byte & 15]; }
        return result;
    }
};
bool Directories(const fs::path& path, bool create) {
    if (!path.is_absolute() || path.root_name().wstring().size() != 2) return false;
    auto current = path.root_path();
    for (const auto& part : path.relative_path()) {
        if (part == L"." || part == L"..") return false;
        current /= part;
        auto attributes = GetFileAttributesW(Native(current).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES && create) {
            if (!CreateDirectoryW(Native(current).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
            attributes = GetFileAttributesW(Native(current).c_str());
        }
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}
std::uint64_t Size(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    Require(file != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)), "storage");
    return (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}
HANDLE Open(const fs::path& path) {
    Require(Directories(path.parent_path(), false), "storage");
    return CreateFileW(Native(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
}
std::string ReadSmall(const fs::path& path, std::size_t limit) {
    Handle file(Open(path)); const auto size = Size(file.value); Require(size <= limit);
    std::string result(static_cast<std::size_t>(size), '\0'); DWORD count = 0;
    Require(!size || (ReadFile(file.value, result.data(), static_cast<DWORD>(size), &count, nullptr) && count == size), "storage");
    return result;
}
std::string FileHash(const fs::path& path, std::uint64_t expected, const Cancelled& cancelled) {
    Handle file(Open(path)); Require(Size(file.value) == expected);
    Hash hash; std::array<char, 65536> bytes{}; DWORD count = 0;
    for (;;) {
        Check(cancelled);
        Require(ReadFile(file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr), "storage");
        if (!count) break;
        hash.Add(bytes.data(), count);
    }
    return hash.Finish();
}
std::wstring Wide(const std::string& value) {
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring result(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
        result.data(), length);
    return result;
}
// The descriptor carries the final download address: the official CDN for
// public packages, or a self-hosted mirror such as
// http://10.0.0.5:9099/sillune/static/package. Only the archive file name is
// fixed; integrity still comes from the archive hash and inventory.
struct Endpoint {
    std::wstring host, path;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    bool secure = true;
    // Plain http is a local mirror, so proxy discovery must not intercept it.
    bool direct = false;
};
Endpoint ParseEndpoint(const std::string& value) {
    Require(value.size() <= 2048 && value.find_first_of("\\\r\n\t#?") == std::string::npos);
    for (const unsigned char ch : value) Require(ch > 32 && ch != 127);
    const auto url = Wide(value);
    Require(!url.empty());
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength =
        parts.dwUserNameLength = parts.dwPasswordLength = static_cast<DWORD>(-1);
    Require(WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts));
    Require((parts.nScheme == INTERNET_SCHEME_HTTPS || parts.nScheme == INTERNET_SCHEME_HTTP) &&
        parts.dwHostNameLength && parts.dwUrlPathLength && !parts.dwExtraInfoLength &&
        !parts.dwUserNameLength && !parts.dwPasswordLength);
    Endpoint endpoint;
    endpoint.host.assign(parts.lpszHostName, parts.dwHostNameLength);
    endpoint.path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
    endpoint.port = parts.nPort;
    endpoint.secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    endpoint.direct = !endpoint.secure;
    return endpoint;
}
// WinHTTP sends the path as written, so the archive name must be the last
// segment and no dot segment may rely on server-side normalization.
bool ArchivePath(const std::wstring& path, const std::string& sha256, const Component& component) {
    const auto name = L"/" + std::wstring(component.archivePrefix) +
        std::wstring(sha256.begin(), sha256.begin() + 16) + L".7z";
    if (path.size() <= name.size() || path.compare(path.size() - name.size(), name.size(), name) != 0) return false;
    for (std::size_t start = 1; start < path.size();) {
        const auto end = path.find(L'/', start);
        const auto segment = path.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        if (segment.empty() || segment == L"." || segment == L"..") return false;
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return true;
}
struct Descriptor { std::string id, url, sha256; std::uint64_t size = 0, unpacked = 0; };
Descriptor Describe(const fs::path& directory, const Component& component) {
    const auto json = Json::parse(ReadSmall(directory / component.descriptor, 16384));
    Require(json.is_object() && json.value("schemaVersion", 0) == 1);
    Descriptor value{json.at("id").get<std::string>(), json.at("url").get<std::string>(),
        json.at("sha256").get<std::string>(), json.at("size").get<std::uint64_t>(), json.at("unpackedBytes").get<std::uint64_t>()};
    Require(Hex(value.id) && Hex(value.sha256) && value.size >= 22 && value.size <= MaxArchive &&
        value.unpacked > 0 && value.unpacked <= MaxUnpacked);
    Require(ArchivePath(ParseEndpoint(value.url).path, value.sha256, component));
    return value;
}
fs::path Relative(std::string_view value) {
    Require(!value.empty() && value.size() <= 2048 && value.front() != '/' && value.back() != '/' &&
        value.find_first_of("\\:") == value.npos &&
        std::none_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; }));
    const auto path = fs::u8path(value);
    Require(!path.is_absolute() && !path.has_root_path());
    for (const auto& component : path) {
        auto part = component.wstring();
        Require(!part.empty() && part != L"." && part != L".." && part.back() != L'.' && part.back() != L' ');
        std::transform(part.begin(), part.end(), part.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
        part = part.substr(0, part.find(L'.'));
        Require(part != L"CON" && part != L"PRN" && part != L"AUX" && part != L"NUL" &&
            !(part.size() == 4 && (part.substr(0, 3) == L"COM" || part.substr(0, 3) == L"LPT") && part[3] >= L'1' && part[3] <= L'9'));
    }
    return path;
}
std::wstring Key(const fs::path& path) {
    auto value = path.generic_wstring();
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return value;
}
Json Inventory(const fs::path& directory, const Descriptor& descriptor) {
    const auto bytes = ReadSmall(directory / L"runtime-inventory.json", 8 * 1024 * 1024);
    Hash hash; hash.Add(bytes.data(), bytes.size()); Require(hash.Finish() == descriptor.id);
    const auto value = Json::parse(bytes);
    Require(value.is_object() && value.contains("files") && value["files"].is_array() &&
        value["files"].size() > 0 && value["files"].size() <= 100000);
    return value;
}
bool PlainFile(const fs::path& path) {
    const auto attributes = GetFileAttributesW(Native(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
        !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}
std::string Narrow(const wchar_t* value) {
    const auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, nullptr, 0, nullptr, nullptr);
    Require(bytes > 1);
    // A -1 length makes the conversion write its terminating NUL too, so the
    // buffer must be `bytes` wide and only the result keeps bytes-1 characters.
    std::string result(static_cast<std::size_t>(bytes), '\0');
    Require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, result.data(), bytes,
        nullptr, nullptr) == bytes);
    result.resize(static_cast<std::size_t>(bytes - 1));
    return result;
}
// A bundled tree predates the descriptor (the installer used to carry the
// player). Its files are pinned by the installer and need no inventory.json.
bool Bundled(const fs::path& directory, const Component& component) {
    for (const auto* required = component.required; *required; ++required) {
        if (!PlainFile(directory / *required)) return false;
    }
    return true;
}
bool Ready(const fs::path& directory, const Descriptor& descriptor, const Component& component) noexcept {
    try {
        const auto inventory = Inventory(directory, descriptor);
        for (const auto* required = component.required; *required; ++required) {
            const auto name = Narrow(*required);
            const auto entry = std::find_if(inventory["files"].begin(), inventory["files"].end(),
                [&](const Json& item) { return item.is_object() && item.value("path", std::string{}) == name; });
            Require(entry != inventory["files"].end());
            Handle file(Open(directory / fs::u8path(name)));
            Require(Size(file.value) == entry->at("bytes").get<std::uint64_t>());
        }
        return true;
    } catch (...) { return false; }
}
fs::path Existing(const fs::path& executable, const fs::path& cacheRoot, const Descriptor& descriptor,
                  const Component& component) {
    const auto bundled = executable / component.folder;
    const auto bundleReady = component.bundleNeedsInventory
        ? Ready(bundled, descriptor, component) : Bundled(bundled, component);
    if (bundleReady) return bundled;
    const auto cached = cacheRoot / component.folder / descriptor.id;
    return Ready(cached, descriptor, component) ? cached : fs::path{};
}

struct InternetHandle {
    HINTERNET value;
    explicit InternetHandle(HINTERNET handle) : value(handle) {}
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
};
// Same callback lifetime fence as application_settings/update_transport.cpp.
class Request {
public:
    explicit Request(HINTERNET handle) : handle_(handle) {}
    ~Request() {
        if (!handle_) return;
        WinHttpCloseHandle(handle_);
        if (attached_) { std::unique_lock lock(mutex_); condition_.wait(lock, [&] { return closed_; }); }
    }
    void Attach() {
        auto context = reinterpret_cast<DWORD_PTR>(this);
        Require(handle_ && WinHttpSetOption(handle_, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)), "network");
        attached_ = WinHttpSetStatusCallback(handle_, Callback, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
            WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK;
        Require(attached_, "network");
    }
    void Begin() { std::lock_guard lock(mutex_); completed_ = bytes_ = error_ = 0; }
    void Await(BOOL started, DWORD event, const Cancelled& cancelled, Clock::time_point deadline) {
        const auto error = started ? ERROR_SUCCESS : GetLastError();
        Require(error == ERROR_SUCCESS || error == ERROR_IO_PENDING, "network");
        std::unique_lock lock(mutex_);
        for (;;) {
            Check(cancelled);
            if (Clock::now() >= deadline || error_ == ERROR_WINHTTP_TIMEOUT) Fail("timeout");
            Require(!error_ && !closed_, "network");
            if (completed_ == event) return;
            condition_.wait_for(lock, std::chrono::milliseconds(20));
        }
    }
    DWORD Bytes() { std::lock_guard lock(mutex_); return bytes_; }
    HINTERNET Get() const { return handle_; }
    std::array<char, 65536> buffer{};
private:
    static void CALLBACK Callback(HINTERNET, DWORD_PTR context, DWORD status, void* info, DWORD length) {
        if (!context) return;
        auto& self = *reinterpret_cast<Request*>(context);
        std::lock_guard lock(self.mutex_);
        if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) self.closed_ = true;
        else if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) self.error_ = info && length == sizeof(WINHTTP_ASYNC_RESULT)
            ? static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError : ERROR_WINHTTP_INTERNAL_ERROR;
        else if (status == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE || status == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE ||
                 status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) { self.completed_ = status; self.bytes_ = length; }
        self.condition_.notify_all();
    }
    HINTERNET handle_;
    bool attached_ = false, closed_ = false;
    DWORD completed_ = 0, bytes_ = 0, error_ = 0;
    std::mutex mutex_;
    std::condition_variable condition_;
};
void Download(const Descriptor& descriptor, const Component& component, const std::string& packageSource,
              const Sink& sink, const Cancelled& cancelled) {
    Check(cancelled);
    // A configured wallpaper repository serves every runtime archive beside
    // its manifests; the descriptor address remains the public default.
    const auto url = packageSource.empty() ? descriptor.url :
        packageSource + "/static/package/" + Narrow(component.archivePrefix) +
        descriptor.sha256.substr(0, 16) + ".7z";
    const auto endpoint = ParseEndpoint(url);
    InternetHandle session(WinHttpOpen(L"SilluneRuntime/1",
        endpoint.direct ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
    Require(session.value && WinHttpSetTimeouts(session.value, 5000, 10000, 15000, 15000), "network");
    InternetHandle connection(WinHttpConnect(session.value, endpoint.host.c_str(), endpoint.port, 0));
    Require(connection.value != nullptr, "network");
    Request request(WinHttpOpenRequest(connection.value, L"GET", endpoint.path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, endpoint.secure ? WINHTTP_FLAG_SECURE : 0));
    request.Attach();
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER, disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    DWORD autologon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    Require(WinHttpSetOption(request.Get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)) &&
        WinHttpSetOption(request.Get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) &&
        WinHttpSetOption(request.Get(), WINHTTP_OPTION_AUTOLOGON_POLICY, &autologon, sizeof(autologon)), "network");
    const auto deadline = Clock::now() + std::chrono::minutes(10);
    request.Begin();
    request.Await(WinHttpSendRequest(request.Get(), L"Accept-Encoding: identity\r\n", static_cast<DWORD>(-1),
        WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(&request)), WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, cancelled, deadline);
    request.Begin();
    request.Await(WinHttpReceiveResponse(request.Get(), nullptr), WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE, cancelled, deadline);
    DWORD status = 0, size = sizeof(status);
    Require(WinHttpQueryHeaders(request.Get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) && status == 200, "network");
    DWORD length = 0; size = sizeof(length);
    if (WinHttpQueryHeaders(request.Get(), WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &length, &size, WINHTTP_NO_HEADER_INDEX)) Require(length == descriptor.size);
    for (;;) {
        request.Begin();
        request.Await(WinHttpReadData(request.Get(), request.buffer.data(), static_cast<DWORD>(request.buffer.size()), nullptr),
            WINHTTP_CALLBACK_STATUS_READ_COMPLETE, cancelled, deadline);
        const auto count = request.Bytes();
        if (!count) break;
        Require(count <= request.buffer.size()); sink(request.buffer.data(), count);
    }
}

struct MappedFile {
    Handle file_, mapping_;
public:
    const Byte* data = nullptr;
    std::uint64_t size = 0;
    explicit MappedFile(const fs::path& path) : file_(Open(path)) {
        size = Size(file_.value); Require(size >= 32 && size <= MaxArchive);
        mapping_.value = CreateFileMappingW(file_.value, nullptr, PAGE_READONLY, 0, 0, nullptr);
        Require(mapping_.value != nullptr, "storage");
        data = static_cast<const Byte*>(MapViewOfFile(mapping_.value, FILE_MAP_READ, 0, 0, 0));
        Require(data != nullptr, "storage");
    }
    ~MappedFile() { if (data) UnmapViewOfFile(data); }
};
struct MemoryStream {
    ILookInStream vt{};
    const Byte* data = nullptr;
    std::uint64_t size = 0, position = 0;
};
MemoryStream& Stream(ILookInStreamPtr value) {
    return *reinterpret_cast<MemoryStream*>(const_cast<ILookInStream*>(value));
}
SRes StreamLook(ILookInStreamPtr value, const void** buffer, size_t* size) {
    auto& stream = Stream(value);
    const auto available = stream.size - stream.position;
    *buffer = stream.data + stream.position;
    *size = static_cast<size_t>(std::min<std::uint64_t>(available, *size));
    return SZ_OK;
}
SRes StreamSkip(ILookInStreamPtr value, size_t offset) {
    auto& stream = Stream(value);
    if (offset > stream.size - stream.position) return SZ_ERROR_INPUT_EOF;
    stream.position += offset;
    return SZ_OK;
}
SRes StreamRead(ILookInStreamPtr value, void* buffer, size_t* size) {
    auto& stream = Stream(value);
    const auto count = std::min<std::uint64_t>(stream.size - stream.position, *size);
    if (count) std::memcpy(buffer, stream.data + stream.position, static_cast<size_t>(count));
    stream.position += count;
    *size = static_cast<size_t>(count);
    return SZ_OK;
}
SRes StreamSeek(ILookInStreamPtr value, Int64* position, ESzSeek origin) {
    auto& stream = Stream(value);
    const Int64 base = origin == SZ_SEEK_SET ? 0
        : origin == SZ_SEEK_CUR ? static_cast<Int64>(stream.position)
        : origin == SZ_SEEK_END ? static_cast<Int64>(stream.size) : -1;
    if (base < 0) return SZ_ERROR_FAIL;
    const Int64 next = base + *position;
    if (next < 0 || static_cast<UInt64>(next) > stream.size) return SZ_ERROR_INPUT_EOF;
    stream.position = static_cast<std::uint64_t>(next);
    *position = next;
    return SZ_OK;
}
const ISzAlloc kArchiveAlloc{SzAlloc, SzFree};
const ISzAlloc kArchiveTempAlloc{SzAllocTemp, SzFreeTemp};
const char* ArchiveError(SRes result) { return result == SZ_ERROR_MEM ? "storage" : "invalid-response"; }
struct SevenZip {
    CSzArEx database{};
    Byte* buffer = nullptr;
    size_t bufferSize = 0;
    SevenZip() { SzArEx_Init(&database); }
    ~SevenZip() {
        ISzAlloc_Free(&kArchiveAlloc, buffer);
        SzArEx_Free(&database, &kArchiveAlloc);
    }
};
std::string Utf8(const UInt16* value, int length) {
    Require(length > 0);
    const auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        reinterpret_cast<const wchar_t*>(value), length, nullptr, 0, nullptr, nullptr);
    Require(bytes > 0);
    std::string result(static_cast<std::size_t>(bytes), '\0');
    Require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        reinterpret_cast<const wchar_t*>(value), length, result.data(), bytes, nullptr, nullptr) == bytes);
    return result;
}
void WriteFileContents(const fs::path& destination, const Byte* bytes, std::uint64_t count, const Cancelled& cancelled) {
    Require(Directories(destination.parent_path(), true), "storage");
    Handle file(CreateFileW(Native(destination).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    Require(file.value != INVALID_HANDLE_VALUE, "storage");
    std::uint64_t written = 0;
    while (written < count) {
        Check(cancelled);
        const auto chunk = static_cast<DWORD>(std::min<std::uint64_t>(count - written, 65536));
        DWORD completed = 0;
        Require(WriteFile(file.value, bytes + written, chunk, &completed, nullptr) && completed == chunk, "storage");
        written += chunk;
    }
}
void Extract(const fs::path& archive, const fs::path& destination, const Descriptor& descriptor,
             const Component& component, const Cancelled& cancelled) {
    // The LZMA SDK leaves CRC table setup to its caller.
    static std::once_flag crcOnce;
    std::call_once(crcOnce, [] { CrcGenerateTable(); });
    MappedFile file(archive);
    MemoryStream stream;
    stream.vt.Look = StreamLook;
    stream.vt.Skip = StreamSkip;
    stream.vt.Read = StreamRead;
    stream.vt.Seek = StreamSeek;
    stream.data = file.data;
    stream.size = file.size;
    SevenZip sevenZip;
    const auto opened = SzArEx_Open(&sevenZip.database, &stream.vt, &kArchiveAlloc, &kArchiveTempAlloc);
    Require(opened == SZ_OK, ArchiveError(opened));
    // The header is untrusted until the descriptor hash matched; bound the
    // declared tree before creating any file.
    std::uint64_t unpacked = 0;
    for (UInt32 index = 0; index < sevenZip.database.NumFiles; ++index) {
        if (SzArEx_IsDir(&sevenZip.database, index)) continue;
        const auto bytes = SzArEx_GetFileSize(&sevenZip.database, index);
        Require(bytes <= MaxUnpacked - unpacked, "invalid-response");
        unpacked += bytes;
    }
    Require(unpacked == descriptor.unpacked, "invalid-response");
    std::map<std::wstring, std::uint64_t> files;
    std::set<std::wstring> names;
    UInt32 block = static_cast<UInt32>(-1);
    for (UInt32 index = 0; index < sevenZip.database.NumFiles; ++index) {
        Check(cancelled);
        const auto& database = sevenZip.database;
        if (SzArEx_IsDir(&database, index)) continue;
        Require(!SzBitWithVals_Check(&database.Attribs, index) ||
            !(database.Attribs.Vals[index] & FILE_ATTRIBUTE_REPARSE_POINT), "invalid-response");
        const auto nameLength = SzArEx_GetFileNameUtf16(&database, index, nullptr);
        Require(nameLength > 1);
        std::vector<UInt16> name(nameLength);
        SzArEx_GetFileNameUtf16(&database, index, name.data());
        auto relative = Utf8(name.data(), static_cast<int>(nameLength - 1));
        std::replace(relative.begin(), relative.end(), '\\', '/');
        const auto path = Relative(relative);
        Require(names.insert(Key(path)).second);
        size_t offset = 0, processed = 0;
        const auto result = SzArEx_Extract(&database, &stream.vt, index, &block,
            &sevenZip.buffer, &sevenZip.bufferSize, &offset, &processed, &kArchiveAlloc, &kArchiveTempAlloc);
        Require(result == SZ_OK, ArchiveError(result));
        Require(processed == SzArEx_GetFileSize(&database, index));
        WriteFileContents(destination / path, processed ? sevenZip.buffer + offset : nullptr, processed, cancelled);
        files.emplace(Key(path), processed);
    }
    const auto inventory = Inventory(destination, descriptor);
    Require(files.erase(L"runtime-inventory.json") == 1 && inventory["files"].size() == files.size());
    for (const auto& entry : inventory["files"]) {
        Check(cancelled);
        const auto path = Relative(entry.at("path").get<std::string>());
        const auto found = files.find(Key(path)); const auto bytes = entry.at("bytes").get<std::uint64_t>();
        const auto sha256 = entry.at("sha256").get<std::string>();
        Require(found != files.end() && found->second == bytes && Hex(sha256) &&
            FileHash(destination / path, bytes, cancelled) == sha256);
        files.erase(found);
    }
    Require(files.empty() && Ready(destination, descriptor, component));
}
std::string Random() {
    std::array<UCHAR, 16> bytes{};
    Require(BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0, "storage");
    std::string value;
    for (const auto byte : bytes) { value += "0123456789abcdef"[byte >> 4]; value += "0123456789abcdef"[byte & 15]; }
    return value;
}
fs::path Ensure(const fs::path& executable, const fs::path& cacheRoot, const Component& component,
                const Cancelled& cancelled, const std::function<void(std::string_view)>& phase,
                const Transport& transport = {}, const std::string& packageSource = {},
                const RuntimeDownloadProgress& progress = {}) {
    Check(cancelled); Require(!cacheRoot.empty() && cacheRoot.is_absolute(), "storage");
    const auto descriptor = Describe(executable, component);
    static std::timed_mutex downloads;
    std::unique_lock lock(downloads, std::defer_lock);
    while (!lock.try_lock_for(std::chrono::milliseconds(20))) Check(cancelled);
    Check(cancelled);
    const auto existing = Existing(executable, cacheRoot, descriptor, component);
    if (!existing.empty()) return existing;
    const auto parent = cacheRoot / component.folder, ready = parent / descriptor.id;
    Require(Directories(parent, true), "storage");
    const auto work = parent / (descriptor.id + "." + Random() + ".tmp");
    Require(CreateDirectoryW(Native(work).c_str(), nullptr) != FALSE, "storage");
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ignored; fs::remove_all(fs::path(Native(path)), ignored); }
    } cleanup{work};
    const auto archive = work / L"runtime.7z", content = work / L"content";
    Require(Directories(content, true), "storage");
    if (phase) phase("downloading");
    {
        Handle file(CreateFileW(Native(archive).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        Require(file.value != INVALID_HANDLE_VALUE, "storage");
        Hash hash; std::uint64_t received = 0;
        const Sink sink = [&](const void* bytes, std::size_t size) {
            Check(cancelled); Require(size <= descriptor.size - received && size <= MAXDWORD);
            DWORD written = 0;
            Require(!size || (WriteFile(file.value, bytes, static_cast<DWORD>(size), &written, nullptr) && written == size), "storage");
            hash.Add(bytes, size); received += size;
            if (progress) progress(received, descriptor.size);
        };
        if (transport) transport(sink, cancelled); else Download(descriptor, component, packageSource, sink, cancelled);
        Check(cancelled); Require(received == descriptor.size && hash.Finish() == descriptor.sha256);
        Require(FlushFileBuffers(file.value) != FALSE, "storage");
    }
    if (phase) phase("extracting");
    Extract(archive, content, descriptor, component, cancelled); Check(cancelled);
    if (!MoveFileExW(Native(content).c_str(), Native(ready).c_str(), MOVEFILE_WRITE_THROUGH))
        Require(Ready(ready, descriptor, component), "storage");
    return ready;
}
}
bool FoliaRuntimeAvailable(const fs::path& executable, const fs::path& accounts) noexcept {
    try {
        return !accounts.empty() && accounts.is_absolute() &&
            !Existing(executable, accounts.parent_path(), Describe(executable, kMusic), kMusic).empty();
    } catch (...) { return false; }
}
bool WallpaperRuntimeAvailable(const fs::path& executable, const fs::path& cacheRoot) noexcept {
    try {
        return !cacheRoot.empty() && cacheRoot.is_absolute() &&
            !Existing(executable, cacheRoot, Describe(executable, kWallpaper), kWallpaper).empty();
    } catch (...) { return false; }
}
fs::path EnsureFoliaRuntime(const fs::path& executable, const fs::path& accounts, const Cancelled& cancelled,
                           const std::function<void(std::string_view)>& phase, const std::string& packageSource) {
    Require(!accounts.empty() && accounts.is_absolute(), "storage");
    return Ensure(executable, accounts.parent_path(), kMusic, cancelled, phase, {}, packageSource);
}
fs::path EnsureWallpaperRuntime(const fs::path& executable, const fs::path& cacheRoot, const Cancelled& cancelled,
                               const std::function<void(std::string_view)>& phase, const std::string& packageSource,
                               const RuntimeDownloadProgress& progress) {
    return Ensure(executable, cacheRoot, kWallpaper, cancelled, phase, {}, packageSource, progress);
}
fs::path EnsureTaskbarFrameworksRuntime(const fs::path& executable, const fs::path& cacheRoot,
                                        const Cancelled& cancelled,
                                        const std::function<void(std::string_view)>& phase,
                                        const std::string& packageSource) {
    return Ensure(executable, cacheRoot, kTaskbarFrameworks, cancelled, phase, {}, packageSource);
}
bool TaskbarFrameworksRuntimeAvailable(const fs::path& executable, const fs::path& cacheRoot) noexcept {
    try {
        return !cacheRoot.empty() && cacheRoot.is_absolute() &&
            !Existing(executable, cacheRoot, Describe(executable, kTaskbarFrameworks), kTaskbarFrameworks).empty();
    } catch (...) { return false; }
}
#ifdef SILLUNE_FOLIA_DOWNLOAD_TESTING
fs::path EnsureFoliaRuntimeForTests(const fs::path& executable, const fs::path& accounts, const Cancelled& cancelled,
    const FoliaRuntimeTestTransport& transport, const std::function<void(std::string_view)>& phase) {
    Require(static_cast<bool>(transport), "unavailable");
    Require(!accounts.empty() && accounts.is_absolute(), "storage");
    return Ensure(executable, accounts.parent_path(), kMusic, cancelled, phase, transport);
}
#endif
}
