#include "platform/windows/webview_page_window.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

// With the loading surface enabled, opening the manager answers at once: a
// plain panel stands at the bounds of the still hidden manager window and
// gives way to it as soon as the first page is ready.
namespace {
using sillune::platform::windows::WebViewPageWindow;
constexpr wchar_t kLoadingClass[] = L"SilluneManagerLoadingSurface";
constexpr ULONGLONG kScenarioDeadlineMilliseconds = 25000;
constexpr UINT kTickMilliseconds = 10;

bool passed = true;
void Check(bool ok, const char* reason) {
    if (ok) return;
    passed = false;
    std::cerr << "FAIL: " << reason << '\n';
}

HWND LoadingSurfaceWindow() {
    HWND found = nullptr;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM context) -> BOOL {
        wchar_t name[64]{};
        GetClassNameW(window, name, 64);
        if (std::wstring(name) == kLoadingClass) *reinterpret_cast<HWND*>(context) = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

void SaveScreenshot(HWND window, const std::filesystem::path& path) {
    RECT client{};
    GetClientRect(window, &client);
    BITMAPINFO bitmapInfo{};
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = client.right;
    bitmapInfo.bmiHeader.biHeight = -client.bottom;
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    void* pixels = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP bitmap = CreateDIBSection(dc, &bitmapInfo, DIB_RGB_COLORS, &pixels, nullptr, 0);
    Check(dc && bitmap && pixels, "screenshot buffer");
    if (!dc || !bitmap || !pixels) return;
    const HGDIOBJ previous = SelectObject(dc, bitmap);
    SendMessageW(window, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    GdiFlush();
    const DWORD bytes = static_cast<DWORD>(client.right) * static_cast<DWORD>(client.bottom) * 4;
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
    header.bfSize = header.bfOffBits + bytes;
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    file.write(reinterpret_cast<const char*>(&bitmapInfo.bmiHeader), sizeof(BITMAPINFOHEADER));
    file.write(static_cast<const char*>(pixels), bytes);
    Check(file.good(), "screenshot written");
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

struct Scenario {
    WebViewPageWindow* window = nullptr;
    std::filesystem::path screenshot;
    ULONGLONG deadline = 0, startedAt = 0, surfaceSeenAt = 0;
    int readyCommands = 0;
    bool surfaceSeen = false, managerHiddenMeanwhile = false, sameBounds = false;
    bool surfaceGoneWhenReady = false, closing = false;

    void ObserveSurface(HWND surface) {
        surfaceSeen = true;
        surfaceSeenAt = GetTickCount64();
        const HWND manager = window->Handle();
        managerHiddenMeanwhile = manager != nullptr && !IsWindowVisible(manager);
        RECT surfaceBounds{}, managerBounds{};
        sameBounds = manager && GetWindowRect(surface, &surfaceBounds) && GetWindowRect(manager, &managerBounds) &&
            EqualRect(&surfaceBounds, &managerBounds) != FALSE;
        SaveScreenshot(surface, screenshot);
    }

    void Tick() {
        if (closing) return;
        if (GetTickCount64() > deadline) {
            Check(false, "loading surface scenario deadline");
            closing = true;
            window->RequestClose();
            return;
        }
        const HWND surface = LoadingSurfaceWindow();
        if (!surfaceSeen && surface && IsWindowVisible(surface) && !readyCommands) ObserveSurface(surface);
        const HWND manager = window->Handle();
        if (!readyCommands || !manager || !IsWindowVisible(manager)) return;
        surfaceGoneWhenReady = surface == nullptr;
        closing = true;
        window->RequestClose();
    }
};

Scenario* scenario = nullptr;
void CALLBACK Tick(HWND, UINT, UINT_PTR, DWORD) {
    if (scenario) scenario->Tick();
}
}  // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    WebViewPageWindow window;
    Scenario state;
    state.window = &window;
    state.screenshot = std::filesystem::path(executable).parent_path() / L"verification" / L"loading-surface" / L"surface.bmp";
    state.startedAt = GetTickCount64();
    state.deadline = state.startedAt + kScenarioDeadlineMilliseconds;
    scenario = &state;
    window.EnableLoadingSurface(false, false);
    const UINT_PTR timer = SetTimer(nullptr, 0, kTickMilliseconds, Tick);
    Check(timer != 0, "loading surface scenario timer");
    const int exitCode = window.Run(GetModuleHandleW(nullptr), [&state](sillune::ui::PageCommand command) {
        if (command == sillune::ui::PageCommand::Ready) ++state.readyCommands;
        return std::wstring(L"{\"version\":1,\"type\":\"settings\",\"clock\":{\"enabled\":false,\"style\":\"mond\"},\"saved\":true}");
    }, true);
    KillTimer(nullptr, timer);
    scenario = nullptr;

    Check(exitCode == 0 && state.readyCommands == 1, "the manager's page became ready and Run ended cleanly");
    Check(state.surfaceSeen, "the loading surface was on screen before the page was ready");
    Check(state.managerHiddenMeanwhile, "the manager itself stayed hidden while its page was loading");
    Check(state.sameBounds, "the loading surface stood exactly where the manager appears");
    Check(state.surfaceGoneWhenReady, "the loading surface was gone once the manager was shown");
    Check(!LoadingSurfaceWindow(), "nothing of the loading surface remains after Run");
    if (passed) std::cout << "PASS loading surface: on screen " << (state.surfaceSeenAt - state.startedAt)
                          << " ms after opening, replaced by the ready manager; screenshot="
                          << state.screenshot.u8string() << '\n';
    return passed ? 0 : 1;
}
