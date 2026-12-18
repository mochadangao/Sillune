#include "platform/windows/wallpaper/web_wallpaper_controller.h"

#include "core/wallpaper/web_url_policy.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "platform/windows/mpv_process_controller.h"
#include "platform/windows/text_util.h"
#include "platform/windows/wallpaper/desktop_wallpaper_host.h"
#include "platform/windows/wallpaper/web_wallpaper_url.h"
#include "platform/windows/webview_com_support.h"

#include <WebView2.h>
#include <psapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <map>
#include <utility>

namespace sillune::platform::windows {
namespace {
namespace fs = std::filesystem;
using webview_detail::ComPtr;
using webview_detail::Handler;

constexpr wchar_t kHostClass[] = L"Sillune.Native.WebWallpaperHost";
constexpr unsigned kEnvironmentTimeoutMs = 15000;
constexpr unsigned kControllerTimeoutMs = 15000;
// The reference local page marks wallpaper-context loads with this query. It is
// appended after percent-encoding, so a page named with '?' is unaffected.
constexpr wchar_t kEntryQuery[] = L"?magpie=1";
constexpr wchar_t kPauseScript[] =
    L"window.__SILLUNE_PAUSED__ = true;"
    L"window.dispatchEvent(new Event('sillune:pause'));";
constexpr wchar_t kResumeScript[] =
    L"window.__SILLUNE_PAUSED__ = false;"
    L"window.dispatchEvent(new Event('sillune:resume'));";

constexpr auto kEnvironmentHandlerId = L"{4e8a3389-c9d8-4bd2-b6b5-124fee6cc14d}";
constexpr auto kControllerHandlerId = L"{6c4819f3-c9b7-4260-8127-c9f5bde7f68c}";
constexpr auto kNavigationStartingId = L"{9adbe429-f36d-432b-9ddc-f8881fbd76e3}";
constexpr auto kNavigationCompletedId = L"{d33a35bf-1c49-4f98-93ab-006e0533fe1c}";
constexpr auto kCapturePreviewCompletedId = L"{697e05e9-3d8f-45fa-96f4-8ffe1ededaf5}";
constexpr auto kNewWindowRequestedId = L"{d4c185fe-c81c-4989-97af-2d3fa7ab5651}";
constexpr auto kPermissionRequestedId = L"{15e1c6a3-c72a-4df3-91d7-d097fbec6bfd}";
constexpr auto kDownloadStartingId = L"{efedc989-c396-41ca-83f7-07f845a55724}";
constexpr unsigned kPreviewTimeoutMs = 2000;
// A still is written to the user's data folder; refuse anything implausible.
constexpr ULONGLONG kMaxPreviewBytes = 64ull << 20;

using CreateEnvironment = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR,
    ICoreWebView2EnvironmentOptions*, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);

fs::path ExecutableDirectory() {
    std::wstring buffer(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (!length || static_cast<std::size_t>(length) >= buffer.size()) return {};
    buffer.resize(length);
    return fs::path(buffer).parent_path();
}

bool StartsWithIgnoreCase(const std::string& value, const char* prefix) {
    std::size_t length = 0;
    while (prefix[length] != '\0') ++length;
    if (value.size() < length) return false;
    for (std::size_t index = 0; index < length; ++index) {
        const unsigned char actual = static_cast<unsigned char>(value[index]);
        if (std::tolower(actual) != static_cast<unsigned char>(prefix[index])) return false;
    }
    return true;
}

// Route http(s) input to the remote URL validation path while leaving every
// other value on the local folder path so error codes stay specific.
bool LooksLikeWebScheme(const std::string& value) {
    return StartsWithIgnoreCase(value, "http://") || StartsWithIgnoreCase(value, "https://");
}

struct EntryTarget {
    bool remote = false;
    std::wstring entry;
    std::wstring directory;
    std::string origin;
};
}  // namespace

struct DisplayState {
    std::uint64_t id = 0;
    std::uint64_t generation = 0;
    HWND host = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    ComPtr<ICoreWebView2_8> mutedView;
    std::wstring entryPath;       // Canonical local index.html or remote URL.
    std::wstring entryDirectory;  // Local only; remote pages gate by origin.
    std::string entryOrigin;      // Canonical origin for remote pages.
    bool remote = false;
    bool paused = false;
    bool loaded = false;
    bool failed = false;

    // Closes the browser before its host window, so WebView2 can detach its
    // child window while the parent still exists.
    ~DisplayState() {
        if (mutedView) mutedView->put_IsMuted(TRUE);
        if (controller) controller->Close();
        if (OwnedWindow(host)) DestroyWindow(host);
    }
};

namespace {
void ApplyViewBounds(DisplayState& state) {
    if (!state.controller || !OwnedWindow(state.host)) return;
    RECT client{};
    if (!GetClientRect(state.host, &client)) return;
    state.controller->put_Bounds(client);
    ComPtr<ICoreWebView2Controller3> controller3;
    if (SUCCEEDED(state.controller->QueryInterface(IID_ICoreWebView2Controller3,
            reinterpret_cast<void**>(controller3.Put())))) {
        const auto dpi = GetDpiForWindow(state.host);
        if (dpi > 0) controller3->put_RasterizationScale(static_cast<double>(dpi) / 96.0);
    }
}

LRESULT CALLBACK HostProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* state = reinterpret_cast<DisplayState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_SIZE || message == WM_DPICHANGED_AFTERPARENT || message == WM_DPICHANGED) {
        if (state) ApplyViewBounds(*state);
        return 0;
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        if (dc) {
            RECT client{};
            GetClientRect(window, &client);
            FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            EndPaint(window, &paint);
        }
        return 0;
    }
    if (message == WM_CLOSE) {
        DestroyWindow(window);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

bool RegisterHostClass() {
    WNDCLASSEXW existing{};
    existing.cbSize = sizeof(existing);
    if (GetClassInfoExW(GetModuleHandleW(nullptr), kHostClass, &existing)) return true;
    WNDCLASSEXW descriptor{};
    descriptor.cbSize = sizeof(descriptor);
    descriptor.hInstance = GetModuleHandleW(nullptr);
    descriptor.lpfnWndProc = HostProcedure;
    descriptor.lpszClassName = kHostClass;
    return RegisterClassExW(&descriptor) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}
}  // namespace

struct WebWallpaperController::Impl : std::enable_shared_from_this<WebWallpaperController::Impl> {
    explicit Impl(HWND parent) : verificationParent(parent) {}
    ~Impl() {
        displays.clear();
        environment.Reset();
        if (comInitialized && ownerThread == GetCurrentThreadId()) CoUninitialize();
        comInitialized = false;
        if (loader) {
            FreeLibrary(loader);
            loader = nullptr;
        }
    }

    HWND verificationParent = nullptr;
    DWORD ownerThread = 0;
    std::string error;
    bool comInitialized = false;
    HMODULE loader = nullptr;
    CreateEnvironment createEnvironment = nullptr;
    std::wstring profileDirectory;
    bool environmentRequested = false;
    bool environmentReady = false;
    bool environmentFailed = false;
    std::uint64_t nextGeneration = 0;
    std::map<std::uint64_t, std::unique_ptr<DisplayState>> displays;
    ComPtr<ICoreWebView2Environment> environment;

    bool Fail(const char* value) { error = value; return false; }
    bool CheckThread() {
        if (!ownerThread) ownerThread = GetCurrentThreadId();
        return ownerThread == GetCurrentThreadId() || Fail("WEB_WALLPAPER_WRONG_THREAD");
    }
    void PumpMessages() {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    template<class Predicate>
    bool WaitUntil(Predicate done, unsigned milliseconds) {
        const auto deadline = GetTickCount64() + milliseconds;
        while (!done()) {
            if (GetTickCount64() >= deadline) return false;
            PumpMessages();
            Sleep(5);
        }
        return true;
    }
    bool EnsureCom() {
        if (comInitialized) return true;
        if (ownerThread && ownerThread != GetCurrentThreadId()) return Fail("WEB_WALLPAPER_WRONG_THREAD");
        const auto result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (result == RPC_E_CHANGED_MODE) return Fail("WEBVIEW_COM_MODE");
        if (FAILED(result)) return Fail("WEBVIEW_COM_FAILED");
        comInitialized = true;
        ownerThread = GetCurrentThreadId();
        return true;
    }
    fs::path ProfilePath() const {
        if (verificationParent) {
            return ExecutableDirectory() / L"test-web-wallpaper-profile" /
                std::to_wstring(GetCurrentProcessId());
        }
        PWSTR local = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return {};
        const auto path = fs::path(local) / L"Sillune" / L"web-wallpaper";
        CoTaskMemFree(local);
        return path;
    }
    void OnEnvironmentReady(HRESULT result, ICoreWebView2Environment* created) {
        environmentRequested = false;
        if (FAILED(result) || !created) {
            environmentFailed = true;
            error = "WEBVIEW_RUNTIME_UNAVAILABLE";
            return;
        }
        environment.CopyFrom(created);
        environmentReady = true;
        diag::Log("web-wallpaper", "WebView2 environment ready");
    }
    bool WaitForEnvironment() {
        if (!WaitUntil([&] { return environmentReady || environmentFailed; },
                       kEnvironmentTimeoutMs)) {
            environmentFailed = true;
            return Fail("WEBVIEW_ENVIRONMENT_TIMEOUT");
        }
        if (!environmentReady) {
            const auto message = error.empty() ? std::string("WEBVIEW_RUNTIME_UNAVAILABLE") : error;
            return Fail(message.c_str());
        }
        return true;
    }
    bool EnsureEnvironment() {
        if (environmentReady) return true;
        if (environmentFailed) return Fail("WEBVIEW_RUNTIME_UNAVAILABLE");
        if (environmentRequested) return WaitForEnvironment();
        if (!loader) {
            const auto directory = ExecutableDirectory();
            if (directory.empty()) return Fail("WEBVIEW_LOADER_MISSING");
            loader = LoadLibraryExW((directory / L"WebView2Loader.dll").c_str(), nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!loader) return Fail("WEBVIEW_LOADER_MISSING");
            auto address = GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions");
            static_assert(sizeof(createEnvironment) == sizeof(address));
            std::memcpy(&createEnvironment, &address, sizeof(createEnvironment));
            if (!createEnvironment) return Fail("WEBVIEW_LOADER_INVALID");
        }
        if (profileDirectory.empty()) {
            const auto path = ProfilePath();
            if (path.empty()) return Fail("WEBVIEW_PROFILE_UNAVAILABLE");
            std::error_code failure;
            fs::create_directories(path, failure);
            if (failure) return Fail("WEBVIEW_PROFILE_UNAVAILABLE");
            profileDirectory = path.wstring();
        }
        const std::weak_ptr<Impl> weak = weak_from_this();
        auto ready = Handler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
            HRESULT, ICoreWebView2Environment*>(kEnvironmentHandlerId,
            [weak](HRESULT result, ICoreWebView2Environment* created) {
                if (const auto self = weak.lock()) self->OnEnvironmentReady(result, created);
                return S_OK;
            });
        environmentRequested = true;
        const auto result = createEnvironment(nullptr, profileDirectory.c_str(), nullptr, ready.Get());
        if (FAILED(result)) {
            environmentRequested = false;
            environmentFailed = true;
            return Fail("WEBVIEW_ENVIRONMENT_FAILED");
        }
        return WaitForEnvironment();
    }
    std::optional<MpvDisplay> FindDisplay(std::uint64_t id) {
        for (const auto& display : EnumerateMpvDisplays()) {
            if (display.id == id) return display;
        }
        Fail("WEB_DISPLAY_NOT_FOUND");
        return {};
    }
    DisplayState* FindState(std::uint64_t id, std::uint64_t generation) {
        const auto found = displays.find(id);
        if (found == displays.end() || !found->second ||
            found->second->generation != generation) return nullptr;
        return found->second.get();
    }
    std::optional<fs::path> CanonicalEntry(const std::string& value) {
        if (value.empty() || value.find('\0') != std::string::npos) return {};
        const auto wide = text::Wide(value);
        if (wide.empty()) return {};
        std::error_code failure;
        auto path = fs::weakly_canonical(fs::path(wide), failure);
        if (failure || !path.is_absolute()) return {};
        if (_wcsicmp(path.filename().wstring().c_str(), L"index.html") != 0) return {};
        if (!fs::is_regular_file(path, failure) || failure) return {};
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return {};
        const auto parent = path.parent_path();
        const auto parentAttributes = GetFileAttributesW(parent.c_str());
        if (parentAttributes == INVALID_FILE_ATTRIBUTES ||
            (parentAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
        return path;
    }
    std::optional<EntryTarget> ResolveEntry(const std::string& value) {
        if (LooksLikeWebScheme(value)) {
            if (!sillune::wallpaper::IsValidWebWallpaperUrl(value)) return {};
            const auto origin = sillune::wallpaper::WebWallpaperUrlOrigin(value);
            const auto wide = text::Wide(value);
            if (origin.empty() || wide.empty()) return {};
            EntryTarget target;
            target.remote = true;
            target.entry = wide;
            target.origin = origin;
            return target;
        }
        const auto canonical = CanonicalEntry(value);
        if (!canonical) return {};
        EntryTarget target;
        target.entry = canonical->wstring();
        target.directory = canonical->parent_path().wstring();
        return target;
    }
    bool Attach(DisplayState& state, const MpvDisplay& display, bool show) {
        if (!OwnedWindow(state.host)) return Fail("WEB_HOST_WINDOW_LOST");
        switch (AttachWallpaperHost(state.host, display.bounds, verificationParent, show)) {
        case WallpaperHostAttach::Attached: return true;
        case WallpaperHostAttach::WindowLost: return Fail("WEB_HOST_WINDOW_LOST");
        case WallpaperHostAttach::DesktopNotReady: return Fail("WEB_DESKTOP_NOT_READY");
        case WallpaperHostAttach::BoundsFailed: return Fail("WEB_HOST_BOUNDS_FAILED");
        case WallpaperHostAttach::VerificationParentInvalid:
            return Fail("WEB_VERIFICATION_PARENT_INVALID");
        case WallpaperHostAttach::Failed: return Fail("WEB_DESKTOP_ATTACH_FAILED");
        }
        return Fail("WEB_DESKTOP_ATTACH_FAILED");
    }
    HWND CreateHost(DisplayState& state) {
        if (!RegisterHostClass()) return nullptr;
        const auto host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kHostClass, L"",
            WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, -32000, -32000, 1, 1,
            nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (host) SetWindowLongPtrW(host, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
        return host;
    }
    void OnControllerReady(std::uint64_t id, std::uint64_t generation, HRESULT result,
                           ICoreWebView2Controller* created) {
        auto* state = FindState(id, generation);
        if (!state) {
            if (created) created->Close();
            return;
        }
        if (FAILED(result) || !created) {
            if (created) created->Close();
            state->failed = true;
            return;
        }
        state->controller.CopyFrom(created);
        if (FAILED(created->get_CoreWebView2(state->view.Put()))) state->failed = true;
    }
    bool CreateController(DisplayState& state) {
        const auto id = state.id;
        const auto generation = state.generation;
        const std::weak_ptr<Impl> weak = weak_from_this();
        auto ready = Handler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
            HRESULT, ICoreWebView2Controller*>(kControllerHandlerId,
            [weak, id, generation](HRESULT result, ICoreWebView2Controller* created) {
                if (const auto self = weak.lock())
                    self->OnControllerReady(id, generation, result, created);
                else if (created)
                    created->Close();
                return S_OK;
            });
        const auto result = environment->CreateCoreWebView2Controller(state.host, ready.Get());
        if (FAILED(result)) return Fail("WEBVIEW_CONTROLLER_FAILED");
        const auto completed = WaitUntil([&] {
            const auto* current = FindState(id, generation);
            return !current || current->controller || current->failed;
        }, kControllerTimeoutMs);
        auto* current = FindState(id, generation);
        if (!current) return Fail("WEBVIEW_CONTROLLER_FAILED");
        if (!completed) {
            current->failed = true;
            return Fail("WEBVIEW_CONTROLLER_TIMEOUT");
        }
        if (!current->controller || !current->view) return Fail("WEBVIEW_CONTROLLER_FAILED");
        return true;
    }
    bool AllowsNavigation(const std::wstring& uri, std::uint64_t id,
                          std::uint64_t generation) {
        const auto* state = FindState(id, generation);
        if (!state) return false;
        if (state->remote) {
            return sillune::wallpaper::WebWallpaperUrlNavigationAllowed(
                text::Utf8(uri), state->entryOrigin);
        }
        return WebWallpaperNavigationAllowed(uri, state->entryDirectory);
    }
    bool Subscribe(DisplayState& state) {
        const std::weak_ptr<Impl> weak = weak_from_this();
        const auto id = state.id;
        const auto generation = state.generation;
        EventRegistrationToken token{};
        auto navigation = Handler<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*,
            ICoreWebView2NavigationStartingEventArgs*>(kNavigationStartingId,
            [weak, id, generation](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                LPWSTR uri = nullptr;
                if (args) args->get_Uri(&uri);
                bool allow = false;
                if (const auto self = weak.lock())
                    allow = self->AllowsNavigation(uri ? uri : L"", id, generation);
                if (!allow && args) args->put_Cancel(TRUE);
                CoTaskMemFree(uri);
                return S_OK;
            });
        if (FAILED(state.view->add_NavigationStarting(navigation.Get(), &token)))
            return Fail("WEBVIEW_SECURITY_FAILED");
        auto frame = Handler<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*,
            ICoreWebView2NavigationStartingEventArgs*>(kNavigationStartingId,
            [weak, id, generation](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                LPWSTR uri = nullptr;
                if (args) args->get_Uri(&uri);
                bool allow = false;
                if (const auto self = weak.lock())
                    allow = self->AllowsNavigation(uri ? uri : L"", id, generation);
                if (!allow && args) args->put_Cancel(TRUE);
                CoTaskMemFree(uri);
                return S_OK;
            });
        if (FAILED(state.view->add_FrameNavigationStarting(frame.Get(), &token)))
            return Fail("WEBVIEW_SECURITY_FAILED");
        auto completed = Handler<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*,
            ICoreWebView2NavigationCompletedEventArgs*>(kNavigationCompletedId,
            [weak, id, generation](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) {
                BOOL success = FALSE;
                if (args) args->get_IsSuccess(&success);
                if (const auto self = weak.lock()) {
                    if (auto* current = self->FindState(id, generation)) {
                        current->loaded = success != FALSE;
                        current->failed = success == FALSE;
                        if (!success) diag::Log("web-wallpaper", "page load failed");
                    }
                }
                return S_OK;
            });
        if (FAILED(state.view->add_NavigationCompleted(completed.Get(), &token)))
            return Fail("WEBVIEW_SECURITY_FAILED");
        auto popup = Handler<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*,
            ICoreWebView2NewWindowRequestedEventArgs*>(kNewWindowRequestedId,
            [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
                if (args) args->put_Handled(TRUE);
                return S_OK;
            });
        if (FAILED(state.view->add_NewWindowRequested(popup.Get(), &token)))
            return Fail("WEBVIEW_SECURITY_FAILED");
        auto permission = Handler<ICoreWebView2PermissionRequestedEventHandler, ICoreWebView2*,
            ICoreWebView2PermissionRequestedEventArgs*>(kPermissionRequestedId,
            [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) {
                if (args) args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
                return S_OK;
            });
        if (FAILED(state.view->add_PermissionRequested(permission.Get(), &token)))
            return Fail("WEBVIEW_SECURITY_FAILED");
        auto download = Handler<ICoreWebView2DownloadStartingEventHandler, ICoreWebView2*,
            ICoreWebView2DownloadStartingEventArgs*>(kDownloadStartingId,
            [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) {
                if (args) {
                    args->put_Cancel(TRUE);
                    args->put_Handled(TRUE);
                }
                return S_OK;
            });
        ComPtr<ICoreWebView2_4> downloads;
        if (FAILED(state.view->QueryInterface(IID_ICoreWebView2_4,
                reinterpret_cast<void**>(downloads.Put()))) ||
            FAILED(downloads->add_DownloadStarting(download.Get(), &token)))
            return Fail("WEBVIEW_SECURITY_FAILED");
        return true;
    }
    bool ApplySecurity(DisplayState& state) {
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(state.view->get_Settings(settings.Put())) || !settings)
            return Fail("WEBVIEW_SECURITY_FAILED");
        const auto applied = SUCCEEDED(settings->put_IsScriptEnabled(TRUE)) &&
            SUCCEEDED(settings->put_IsWebMessageEnabled(FALSE)) &&
            SUCCEEDED(settings->put_AreDefaultScriptDialogsEnabled(FALSE)) &&
            SUCCEEDED(settings->put_IsStatusBarEnabled(FALSE)) &&
            SUCCEEDED(settings->put_AreDevToolsEnabled(FALSE)) &&
            SUCCEEDED(settings->put_AreDefaultContextMenusEnabled(FALSE)) &&
            SUCCEEDED(settings->put_IsBuiltInErrorPageEnabled(FALSE)) &&
            SUCCEEDED(settings->put_IsZoomControlEnabled(FALSE)) &&
            SUCCEEDED(settings->put_AreHostObjectsAllowed(FALSE));
        if (!applied) return Fail("WEBVIEW_SECURITY_FAILED");
        ComPtr<ICoreWebView2Settings3> settings3;
        if (SUCCEEDED(settings->QueryInterface(IID_ICoreWebView2Settings3,
                reinterpret_cast<void**>(settings3.Put())))) {
            settings3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
        } else {
            diag::Log("web-wallpaper", "browser accelerator setting unavailable");
        }
        ComPtr<ICoreWebView2_8> muted;
        if (FAILED(state.view->QueryInterface(IID_ICoreWebView2_8,
                reinterpret_cast<void**>(muted.Put()))) ||
            FAILED(muted->put_IsMuted(TRUE))) {
            // Web wallpapers are always muted; an old runtime without the mute
            // control would let an obscured page keep playing audio.
            return Fail("WEBVIEW_MUTE_UNAVAILABLE");
        }
        state.mutedView = std::move(muted);
        return Subscribe(state);
    }
    bool NavigateState(DisplayState& state, const EntryTarget& entry) {
        state.entryPath = entry.entry;
        state.entryDirectory = entry.directory;
        state.entryOrigin = entry.origin;
        state.remote = entry.remote;
        state.loaded = false;
        state.failed = false;
        if (entry.remote) {
            // Do not append any query: the address may already carry one and
            // signed URLs would reject an extra parameter.
            if (FAILED(state.view->Navigate(entry.entry.c_str())))
                return Fail("WEBVIEW_NAVIGATION_FAILED");
            return true;
        }
        const auto url = WebWallpaperFileUrl(entry.entry);
        if (!url) return Fail("WEB_WALLPAPER_PATH_INVALID");
        const auto target = *url + kEntryQuery;
        if (FAILED(state.view->Navigate(target.c_str()))) return Fail("WEBVIEW_NAVIGATION_FAILED");
        return true;
    }
    bool StartFresh(std::uint64_t id, const MpvDisplay& display, const EntryTarget& entry) {
        auto state = std::make_unique<DisplayState>();
        state->id = id;
        state->generation = ++nextGeneration;
        state->entryPath = entry.entry;
        state->entryDirectory = entry.directory;
        state->entryOrigin = entry.origin;
        state->remote = entry.remote;
        state->host = CreateHost(*state);
        if (!state->host) return Fail("WEB_HOST_WINDOW_FAILED");
        auto* pointer = state.get();
        displays[id] = std::move(state);
        if (!Attach(*pointer, display, false)) {
            displays.erase(id);
            return false;
        }
        if (!CreateController(*pointer)) {
            displays.erase(id);
            return false;
        }
        if (!ApplySecurity(*pointer)) {
            displays.erase(id);
            return false;
        }
        if (!NavigateState(*pointer, entry)) {
            displays.erase(id);
            return false;
        }
        ApplyViewBounds(*pointer);
        pointer->controller->put_IsVisible(TRUE);
        pointer->paused = false;
        if (!Attach(*pointer, display, true)) {
            displays.erase(id);
            return false;
        }
        error.clear();
        return true;
    }
};

WebWallpaperController::WebWallpaperController(HWND verificationParent)
    : impl_(std::make_shared<Impl>(verificationParent)) {}

WebWallpaperController::~WebWallpaperController() = default;

bool WebWallpaperController::Start(std::uint64_t displayId, const std::string& entryPath) {
    if (!impl_->CheckThread()) return false;
    const auto entry = impl_->ResolveEntry(entryPath);
    if (!entry) return impl_->Fail(LooksLikeWebScheme(entryPath)
        ? "WEB_WALLPAPER_URL_INVALID" : "WEB_WALLPAPER_PATH_INVALID");
    const auto display = impl_->FindDisplay(displayId);
    if (!display) return false;
    if (!impl_->EnsureCom() || !impl_->EnsureEnvironment()) return false;
    const auto found = impl_->displays.find(displayId);
    if (found != impl_->displays.end() && found->second->controller &&
        OwnedWindow(found->second->host)) {
        if (!impl_->NavigateState(*found->second, *entry)) return false;
        if (!impl_->Attach(*found->second, *display, !found->second->paused)) return false;
        impl_->error.clear();
        return true;
    }
    if (found != impl_->displays.end()) impl_->displays.erase(found);
    return impl_->StartFresh(displayId, *display, *entry);
}

bool WebWallpaperController::Command(std::uint64_t displayId,
                                     sillune::wallpaper::MpvCommand command) {
    if (!impl_->CheckThread()) return false;
    const auto found = impl_->displays.find(displayId);
    if (found == impl_->displays.end() || !found->second->controller || !found->second->view)
        return impl_->Fail("WEB_NOT_RUNNING");
    auto& state = *found->second;
    const bool paused = command == sillune::wallpaper::MpvCommand::Pause;
    state.paused = paused;
    if (state.mutedView) state.mutedView->put_IsMuted(TRUE);
    state.controller->put_IsVisible(paused ? FALSE : TRUE);
    state.view->ExecuteScript(paused ? kPauseScript : kResumeScript, nullptr);
    if (!paused) {
        const auto display = impl_->FindDisplay(displayId);
        if (!display) return false;
        if (!impl_->Attach(state, *display, true)) return false;
        ApplyViewBounds(state);
    }
    impl_->error.clear();
    return true;
}

bool WebWallpaperController::SavePreview(std::uint64_t displayId, const std::wstring& path) {
    if (!impl_->CheckThread()) return false;
    const auto found = impl_->displays.find(displayId);
    if (found == impl_->displays.end() || !found->second || !found->second->controller ||
        !found->second->view || !OwnedWindow(found->second->host)) {
        return impl_->Fail("WEB_NOT_RUNNING");
    }
    auto& state = *found->second;
    // Keep LastError empty for the quiet retries below, so the session does not
    // report "not painted yet" as a capture failure.
    impl_->error.clear();
    // A page that has not painted yet, or is hidden while paused, would only
    // produce a blank or stale still; the session retries on its next poll.
    if (!state.loaded || state.paused) return false;
    ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.Put()))) return false;
    bool completed = false;
    HRESULT capture = E_FAIL;
    auto handler = Handler<ICoreWebView2CapturePreviewCompletedHandler, HRESULT>(
        kCapturePreviewCompletedId, [&](HRESULT result) {
            capture = result;
            completed = true;
            return S_OK;
        });
    if (FAILED(state.view->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_JPEG,
            stream.Get(), handler.Get()))) {
        return impl_->Fail("WEBVIEW_PREVIEW_FAILED");
    }
    if (!impl_->WaitUntil([&] { return completed; }, kPreviewTimeoutMs) || FAILED(capture))
        return false;
    STATSTG description{};
    if (FAILED(stream->Stat(&description, STATFLAG_NONAME))) return false;
    const auto bytes = description.cbSize.QuadPart;
    if (!bytes || bytes > kMaxPreviewBytes) return false;
    HGLOBAL memory = nullptr;
    if (FAILED(GetHGlobalFromStream(stream.Get(), &memory)) || !memory) return false;
    const auto data = GlobalLock(memory);
    if (!data) return false;
    const auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    const bool wrote = file != INVALID_HANDLE_VALUE && bytes <= MAXDWORD &&
        WriteFile(file, data, static_cast<DWORD>(bytes), &written, nullptr) != FALSE &&
        written == static_cast<DWORD>(bytes);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    GlobalUnlock(memory);
    if (!wrote) {
        DeleteFileW(path.c_str());
        return impl_->Fail("WEBVIEW_PREVIEW_WRITE_FAILED");
    }
    impl_->error.clear();
    return true;
}

bool WebWallpaperController::Navigate(std::uint64_t displayId, const std::string& entryPath) {
    if (!impl_->CheckThread()) return false;
    const auto entry = impl_->ResolveEntry(entryPath);
    if (!entry) return impl_->Fail(LooksLikeWebScheme(entryPath)
        ? "WEB_WALLPAPER_URL_INVALID" : "WEB_WALLPAPER_PATH_INVALID");
    const auto found = impl_->displays.find(displayId);
    if (found == impl_->displays.end() || !found->second->controller ||
        !OwnedWindow(found->second->host)) {
        return Start(displayId, entryPath);
    }
    return impl_->NavigateState(*found->second, *entry);
}

void WebWallpaperController::Stop(std::uint64_t displayId) {
    if (!impl_->CheckThread()) return;
    const auto found = impl_->displays.find(displayId);
    if (found == impl_->displays.end()) return;
    if (found->second->mutedView) found->second->mutedView->put_IsMuted(TRUE);
    impl_->displays.erase(found);
}

bool WebWallpaperController::Recover(std::uint64_t displayId) {
    if (!impl_->CheckThread()) return false;
    const auto found = impl_->displays.find(displayId);
    if (found == impl_->displays.end() || !found->second) return impl_->Fail("WEB_NOT_RUNNING");
    auto& state = *found->second;
    const auto display = impl_->FindDisplay(displayId);
    if (!display) return false;
    if (OwnedWindow(state.host) && state.controller && state.view) {
        if (!impl_->Attach(state, *display, !state.paused)) return false;
        if (!state.paused) {
            state.controller->put_IsVisible(TRUE);
            ApplyViewBounds(state);
        }
        impl_->error.clear();
        return true;
    }
    // Explorer destroyed the layer and our host with it; rebuild the view.
    const auto entry = state.entryPath;
    const bool paused = state.paused;
    impl_->displays.erase(found);
    if (!Start(displayId, text::Utf8(entry))) return false;
    if (paused) Command(displayId, sillune::wallpaper::MpvCommand::Pause);
    return true;
}

void WebWallpaperController::Pump() {
    if (!impl_->CheckThread()) return;
    impl_->PumpMessages();
}

bool WebWallpaperController::IsActive(std::uint64_t displayId) const {
    const auto found = impl_->displays.find(displayId);
    return found != impl_->displays.end() && found->second->controller &&
        found->second->view && OwnedWindow(found->second->host);
}

bool WebWallpaperController::Failed(std::uint64_t displayId) const {
    const auto found = impl_->displays.find(displayId);
    return found != impl_->displays.end() && found->second && found->second->failed;
}

std::vector<std::uint64_t> WebWallpaperController::ActiveDisplays() const {
    std::vector<std::uint64_t> result;
    for (const auto& entry : impl_->displays) {
        if (IsActive(entry.first)) result.push_back(entry.first);
    }
    return result;
}

std::uint64_t WebWallpaperController::PrivateBytes(std::uint64_t displayId) const {
    const auto found = impl_->displays.find(displayId);
    if (found == impl_->displays.end() || !found->second->view) return 0;
    UINT32 processId = 0;
    if (FAILED(found->second->view->get_BrowserProcessId(&processId)) || !processId) return 0;
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ,
                                     FALSE, processId);
    if (!process) return 0;
    PROCESS_MEMORY_COUNTERS counters{};
    const auto measured = K32GetProcessMemoryInfo(process, &counters, sizeof(counters));
    CloseHandle(process);
    return measured ? counters.PagefileUsage : 0;
}

std::optional<std::pair<std::uint32_t, std::uint64_t>>
WebWallpaperController::BrowserIdentity() const {
    for (const auto& entry : impl_->displays) {
        if (!entry.second->view) continue;
        UINT32 processId = 0;
        if (FAILED(entry.second->view->get_BrowserProcessId(&processId)) || !processId) continue;
        const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
        if (!process) continue;
        FILETIME created{}, exited{}, kernel{}, user{};
        const auto read = GetProcessTimes(process, &created, &exited, &kernel, &user);
        CloseHandle(process);
        if (!read) continue;
        const auto stamp = (static_cast<std::uint64_t>(created.dwHighDateTime) << 32) |
            created.dwLowDateTime;
        return std::make_pair(static_cast<std::uint32_t>(processId), stamp);
    }
    return {};
}

std::string WebWallpaperController::LastError() const {
    return impl_->error;
}

bool WebWallpaperController::WaitForLoad(std::uint64_t displayId,
                                         unsigned timeoutMilliseconds) {
    if (!impl_->CheckThread()) return false;
    const auto found = impl_->displays.find(displayId);
    if (found == impl_->displays.end() || !found->second) return impl_->Fail("WEB_NOT_RUNNING");
    const auto generation = found->second->generation;
    const auto done = [&] {
        const auto* current = impl_->FindState(displayId, generation);
        return !current || current->loaded || current->failed;
    };
    if (!impl_->WaitUntil(done, timeoutMilliseconds)) return impl_->Fail("WEBVIEW_NAVIGATION_TIMEOUT");
    const auto* current = impl_->FindState(displayId, generation);
    if (!current) return impl_->Fail("WEB_NOT_RUNNING");
    if (!current->loaded) return impl_->Fail("WEBVIEW_NAVIGATION_FAILED");
    impl_->error.clear();
    return true;
}

}  // namespace sillune::platform::windows
