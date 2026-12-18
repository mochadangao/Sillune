// Manual P2 acceptance: hosts a real WebView2 page inside a verification
// window, so it never touches the live desktop wallpaper layer. Not part of the
// default build because it needs the Edge WebView2 Runtime installed.
#include "platform/windows/mpv_process_controller.h"
#include "platform/windows/wallpaper/web_wallpaper_controller.h"
#include "verification_profile_cleanup.h"

#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

namespace {
namespace fs = std::filesystem;
using sillune::platform::windows::EnumerateMpvDisplays;
using sillune::platform::windows::WebWallpaperController;
using sillune::wallpaper::MpvCommand;

void Expect(bool value, const char* reason) {
    if (!value) { std::cerr << "FAIL: " << reason << '\n'; std::exit(1); }
}
LRESULT CALLBACK ParentProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    return DefWindowProcW(window, message, wparam, lparam);
}
unsigned long long ProcessCpuMilliseconds(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
    ULARGE_INTEGER kernelTime{}, userTime{};
    kernelTime.LowPart = kernel.dwLowDateTime;
    kernelTime.HighPart = kernel.dwHighDateTime;
    userTime.LowPart = user.dwLowDateTime;
    userTime.HighPart = user.dwHighDateTime;
    return (kernelTime.QuadPart + userTime.QuadPart) / 10000;
}
void Hold(WebWallpaperController& controller, unsigned milliseconds) {
    const auto until = GetTickCount64() + milliseconds;
    do {
        controller.Pump();
        Sleep(10);
    } while (GetTickCount64() < until);
}
HWND CreateVerificationParent() {
    WNDCLASSEXW descriptor{};
    descriptor.cbSize = sizeof(descriptor);
    descriptor.hInstance = GetModuleHandleW(nullptr);
    descriptor.lpfnWndProc = ParentProcedure;
    descriptor.lpszClassName = L"Sillune.WebWallpaperSmokeParent";
    if (!RegisterClassExW(&descriptor) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;
    return CreateWindowExW(0, descriptor.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
                           0, 0, 640, 360, nullptr, nullptr, descriptor.hInstance, nullptr);
}
void CopyPage(const fs::path& source, const fs::path& directory) {
    std::error_code failure;
    fs::create_directories(directory, failure);
    Expect(!failure, "create the page destination");
    fs::copy(source, directory,
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, failure);
    Expect(!failure, "copy the page folder");
    Expect(fs::is_regular_file(directory / "index.html"), "the page folder has index.html");
}
}
int main(int argc, char** argv) {
    unsigned soakSeconds = 0;
    fs::path pageSource = SILLUNE_WEB_FIXTURE_DIR;
    std::string remoteUrl;
    fs::path previewOutput;
    bool customPage = false;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--soak-seconds" && index + 1 < argc)
            soakSeconds = static_cast<unsigned>(std::strtoul(argv[++index], nullptr, 10));
        else if (argument == "--page" && index + 1 < argc) {
            pageSource = fs::u8path(argv[++index]);
            customPage = true;
        } else if (argument == "--url" && index + 1 < argc) {
            remoteUrl = argv[++index];
            customPage = true;
        } else if (argument == "--preview" && index + 1 < argc) {
            previewOutput = fs::u8path(argv[++index]);
        } else
            Expect(false, "usage: [--soak-seconds N] [--page FOLDER | --url URL] [--preview IMAGE]");
    }
    Expect(soakSeconds <= 3600, "soak window is bounded");
    Expect(!customPage || (remoteUrl.empty() ? fs::is_regular_file(pageSource / "index.html") :
        remoteUrl.rfind("http://", 0) == 0 || remoteUrl.rfind("https://", 0) == 0),
        "the page source is a local folder or an http(s) URL");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto profileBase = sillune::test::ExecutableDirectory() / L"test-web-wallpaper-profile";
    sillune::test::RemoveStaleProfiles(profileBase);
    const auto fixture = fs::absolute(fs::current_path() / "build-artifacts" / "fixtures" /
        ("sillune-web-wallpaper-smoke-" + std::to_string(GetTickCount64())));
    std::string target;
    if (remoteUrl.empty()) {
        CopyPage(pageSource, fixture);
        target = (fixture / "index.html").u8string();
    } else {
        std::error_code directoryError;
        fs::create_directories(fixture, directoryError);
        Expect(!directoryError, "create the smoke output directory");
        target = remoteUrl;
    }
    const auto parent = CreateVerificationParent();
    Expect(parent != nullptr, "create the verification parent window");
    const auto displays = EnumerateMpvDisplays();
    Expect(!displays.empty(), "enumerate at least one display");
    const auto displayId = displays.front().id;
    HANDLE browserProcess = nullptr;
    {
        WebWallpaperController controller(parent);
        const auto startTime = GetTickCount64();
        Expect(controller.Start(displayId, target),
            "start the web wallpaper");
        Expect(controller.IsActive(displayId), "the display reports an active web view");
        Expect(controller.WaitForLoad(displayId, 15000), "the page finishes loading");
        // The session writes this preview as the Windows wallpaper so the
        // desktop glass backdrop follows a web wallpaper like image/video kinds.
        const auto stillPath = previewOutput.empty() ? fixture / "sign-in-still.jpg" : previewOutput;
        const bool savedPreview = controller.SavePreview(displayId, stillPath.wstring());
        if (!savedPreview) std::cerr << "SavePreview last error: " << controller.LastError() << '\n';
        Expect(savedPreview, "capture a still of the painted page");
        std::error_code stillError;
        Expect(fs::is_regular_file(stillPath, stillError) &&
            fs::file_size(stillPath, stillError) > 0,
            "the sign-in still is a non-empty image");
        std::cout << "web wallpaper preview: " << stillPath.u8string() << "\n";
        // Report the P2 budget measurement; a cold profile can be slower than a
        // warm one, so the number is evidence rather than a hard gate here.
        std::cout << "web wallpaper first load: " << GetTickCount64() - startTime << " ms\n";
        Expect(controller.PrivateBytes(displayId) > 0, "browser private bytes are measurable");
        const auto browser = controller.BrowserIdentity();
        Expect(browser.has_value(), "the browser process is identifiable");
        // Hold a handle on the shared browser process so teardown can prove it
        // actually exits; WebView2 renders out of process, so closing the host
        // window alone would still leave msedgewebview2.exe running.
        browserProcess = OpenProcess(
            SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, browser->first);
        Expect(browserProcess != nullptr, "open the browser process for exit observation");
        // Record the pause CPU effect through the real browser process, not a
        // mock: the fixture animates continuously, so hiding the view should
        // visibly reduce its CPU time over an equal observation window.
        constexpr unsigned kSampleMilliseconds = 3000;
        const auto playingBefore = ProcessCpuMilliseconds(browserProcess);
        Hold(controller, kSampleMilliseconds);
        const auto playingCpu = ProcessCpuMilliseconds(browserProcess) - playingBefore;
        Expect(controller.Command(displayId, MpvCommand::Pause), "pause the page");
        controller.Pump();
        Expect(controller.IsActive(displayId), "a paused page stays attached");
        Hold(controller, kSampleMilliseconds);
        const auto pausedCpu = ProcessCpuMilliseconds(browserProcess) -
            playingBefore - playingCpu;
        std::cout << "web wallpaper CPU: playing " << playingCpu << " ms, paused "
                  << pausedCpu << " ms per " << kSampleMilliseconds << " ms window\n";
        Expect(controller.Command(displayId, MpvCommand::Resume), "resume the page");
        Expect(controller.Recover(displayId), "reattach to the same verification parent");
        Expect(controller.ActiveDisplays().size() == 1, "exactly one active display");
        if (soakSeconds) {
            const auto soakStart = GetTickCount64();
            const auto initialBytes = controller.PrivateBytes(displayId);
            auto nextReport = soakStart + 30000;
            while (GetTickCount64() - soakStart < soakSeconds * 1000ull) {
                controller.Pump();
                Sleep(10);
                const auto now = GetTickCount64();
                if (now < nextReport) continue;
                Expect(controller.IsActive(displayId), "the page stays attached during the soak");
                Expect(WaitForSingleObject(browserProcess, 0) == WAIT_TIMEOUT,
                    "the browser process stays alive during the soak");
                std::cout << "web wallpaper soak " << (now - soakStart) / 1000
                          << " s, private " << (controller.PrivateBytes(displayId) >> 20)
                          << " MB\n";
                nextReport = now + 30000;
            }
            std::cout << "web wallpaper soak: " << soakSeconds << " s, private "
                      << (initialBytes >> 20) << " MB -> "
                      << (controller.PrivateBytes(displayId) >> 20) << " MB\n";
        }
        controller.Stop(displayId);
        Expect(!controller.IsActive(displayId), "stop removes the view");
        Expect(controller.ActiveDisplays().empty(), "no display remains active");
        Expect(GetWindow(parent, GW_CHILD) == nullptr, "stop destroys the host window");
    }
    Expect(WaitForSingleObject(browserProcess, 20000) == WAIT_OBJECT_0,
        "controller teardown releases the WebView2 browser process");
    CloseHandle(browserProcess);
    sillune::test::RemoveOwnProfile(profileBase);
    DestroyWindow(parent);
    std::error_code ignored;
    fs::remove_all(fixture, ignored);
    std::cout << "web wallpaper controller smoke test passed\n";
}
