// Manual P5 acceptance: the production wallpaper session imports two local web
// wallpaper folders, switches between them, applies one to a real WebView2 view
// inside a verification parent, and restores it across a session restart. Not
// part of the default build or test run because it needs the Edge WebView2
// Runtime.
#include "apps/shell/wallpaper_session.h"
#include "core/wallpaper/library.h"
#include "platform/windows/mpv_process_controller.h"
#include "vendor/nlohmann/json.hpp"
#include "verification_profile_cleanup.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef SILLUNE_WEB_FIXTURE_DIR
#error "SILLUNE_WEB_FIXTURE_DIR must name the committed web fixture folder"
#endif

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Session = sillune::shell::WallpaperSession;
using Action = sillune::ui::WallpaperAction;

void Expect(bool value, const char* reason) {
    if (!value) {
        std::cerr << "FAIL: " << reason << '\n';
        throw std::runtime_error(reason);
    }
}
void Pump(unsigned milliseconds) {
    const auto until = GetTickCount64() + milliseconds;
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(5);
    } while (GetTickCount64() < until);
}
bool Wait(const std::function<bool()>& condition, unsigned timeout = 3000) {
    const auto until = GetTickCount64() + timeout;
    do {
        Pump(1);
        if (condition()) return true;
    } while (GetTickCount64() < until);
    return false;
}
std::string Utf8(const std::wstring& value) {
    const auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    Expect(size > 0, "snapshot contains valid UTF-16");
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
        result.data(), size, nullptr, nullptr);
    return result;
}
Json State(const Session& session) {
    const auto text = session.State();
    return text.empty() ? Json::object() : Json::parse(Utf8(text));
}
Json Screen(const Json& state, std::uint64_t display) {
    if (!state.is_object() || !state.contains("displays") || !state["displays"].is_array())
        return Json::object();
    for (const auto& item : state["displays"])
        if (item.value("id", std::string{}) == std::to_string(display)) return item;
    return Json::object();
}
void CopyFixture(const fs::path& directory) {
    std::error_code failure;
    fs::create_directories(directory, failure);
    Expect(!failure, "create the fixture destination");
    fs::copy(SILLUNE_WEB_FIXTURE_DIR, directory,
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, failure);
    Expect(!failure, "copy the committed fixture folder");
    Expect(fs::is_regular_file(directory / "index.html"), "the fixture folder has index.html");
}
HWND CreateVerificationParent() {
    return CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC",
        L"Web wallpaper session fixture", WS_POPUP, -30000, -30000, 640, 360,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}
std::vector<std::string> WebIds(const Session& session) {
    std::vector<std::string> ids;
    const auto state = State(session);
    if (!state.contains("library") || !state["library"].is_array()) return ids;
    for (const auto& item : state["library"])
        if (item.value("kind", std::string{}) == "web")
            ids.push_back(item.value("id", std::string{}));
    return ids;
}
unsigned DirectChildren(HWND parent) {
    unsigned count = 0;
    for (HWND child = GetWindow(parent, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        ++count;
    return count;
}
std::string IdForTitle(const Session& session, const std::string& title) {
    const auto state = State(session);
    if (!state.contains("library") || !state["library"].is_array()) return {};
    for (const auto& item : state["library"])
        if (item.value("title", std::string{}) == title)
            return item.value("id", std::string{});
    return {};
}
std::string IdForKind(const Session& session, const std::string& kind) {
    const auto state = State(session);
    if (!state.contains("library") || !state["library"].is_array()) return {};
    for (const auto& item : state["library"])
        if (item.value("kind", std::string{}) == kind)
            return item.value("id", std::string{});
    return {};
}
void Write(const fs::path& path, const std::string& value) {
    std::ofstream stream(path, std::ios::binary);
    stream << value;
    Expect(static_cast<bool>(stream), "write the video stub source");
}
HWND ChildOf(HWND parent) {
    return GetWindow(parent, GW_CHILD);
}
fs::path StubPlayer() {
    const auto directory = sillune::test::ExecutableDirectory();
    const auto beside = directory / L"sillune-mpv-process-controller-test.exe";
    if (fs::is_regular_file(beside)) return beside;
    // This test runs from the build root, while the session test that owns the
    // IPC stub lives under tests/unit.
    return directory / L"tests" / L"unit" / L"sillune-mpv-process-controller-test.exe";
}
struct ProfileCleanup {
    fs::path base;
    ~ProfileCleanup() { sillune::test::RemoveOwnProfile(base); }
};
}
int main(int argc, char** argv) {
    fs::path externalPage;
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--page" && index + 1 < argc) externalPage = fs::u8path(argv[++index]);
        else Expect(false, "usage: [--page FOLDER]");
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto base = fs::absolute(fs::current_path() / "wallpaper-web-session-fixture" /
        (std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64())));
    const auto root = base / "library";
    const auto source = base / "source";
    const auto secondSource = base / "source-second";
    const auto videoSource = base / "stub-video.mp4";
    const auto profileBase = sillune::test::ExecutableDirectory() / L"test-web-wallpaper-profile";
    sillune::test::RemoveStaleProfiles(profileBase);
    const ProfileCleanup profileCleanup{profileBase};
    fs::create_directories(root);
    Write(videoSource, "Controlled web session video stub");
    CopyFixture(source);
    CopyFixture(secondSource);
    const auto parent = CreateVerificationParent();
    Expect(parent != nullptr, "create the verification parent window");
    const auto displays = sillune::platform::windows::EnumerateMpvDisplays();
    Expect(!displays.empty(), "enumerate at least one display");
    const auto display = displays.front().id;
    const auto stub = StubPlayer();
    Expect(fs::is_regular_file(stub), "the sibling mpv controller test supplies the video stub");
    std::string lastApplied;
    sillune::shell::WallpaperSessionOptions options;
    options.root = root.u8string();
    options.executable = stub.wstring();
    options.verification = true;
    options.verificationParent = parent;
    try {
        {
            Session session(GetModuleHandleW(nullptr), options, [](const auto&) {});
            Expect(session.Restore(), "restore the web wallpaper session");
            Expect(Wait([&] { return !session.State().empty() && !session.HasWork(); }),
                "the web session publishes its initial state");
            session.HandleDroppedFiles({source.wstring(), secondSource.wstring(),
                (source / "failing").wstring(), videoSource.wstring()});
            Expect(Wait([&] {
                const auto state = State(session);
                return state.value("library", Json::array()).size() >= 4 && !session.HasWork();
            }, 10000), "dropped folders and the video file import");
            const auto ids = WebIds(session);
            const auto failingId = IdForTitle(session, "failing");
            const auto videoId = IdForKind(session, "video");
            std::vector<std::string> goodIds;
            for (const auto& id : ids)
                if (id != failingId) goodIds.push_back(id);
            Expect(ids.size() == 3 && goodIds.size() == 2 && !videoId.empty() &&
                State(session).value("error", std::string{}).empty(),
                "imports two web wallpapers, one failing page and one video without an error");
            sillune::ui::WallpaperPageCommand command;
            command.action = Action::Apply;
            command.id = goodIds[0];
            command.display = display;
            session.HandlePage(command);
            Expect(Wait([&] { return Screen(State(session), display).value("state", "") == "playing"; }, 20000),
                "the web wallpaper starts on the verification desktop");
            Expect(DirectChildren(parent) == 1, "one web wallpaper owns one host window");
            const auto webHost = ChildOf(parent);
            Expect(webHost != nullptr, "the web wallpaper exposes its host window");
            // One display owns one wallpaper: switching kinds must start the new
            // host before releasing the old one, and must never leave both alive.
            command.id = videoId;
            session.HandlePage(command);
            Expect(Wait([&] {
                const auto screen = Screen(State(session), display);
                return screen.value("state", "") == "playing" &&
                    screen.value("wallpaperId", "") == videoId;
            }, 10000), "switching from a web wallpaper to a video wallpaper plays");
            const auto videoHost = ChildOf(parent);
            Expect(videoHost != nullptr && videoHost != webHost && !IsWindow(webHost),
                "the web host window closes after the video player starts");
            Expect(DirectChildren(parent) == 1,
                "one display keeps exactly one wallpaper host across kinds");
            command.id = goodIds[0];
            session.HandlePage(command);
            Expect(Wait([&] {
                const auto screen = Screen(State(session), display);
                return screen.value("state", "") == "playing" &&
                    screen.value("wallpaperId", "") == goodIds[0];
            }, 20000), "switching from a video wallpaper back to web plays");
            const auto secondWebHost = ChildOf(parent);
            Expect(secondWebHost != nullptr && secondWebHost != videoHost && !IsWindow(videoHost),
                "the video host window closes after the web page starts");
            Expect(DirectChildren(parent) == 1,
                "the video host does not linger beside the web host");
            if (!externalPage.empty()) {
                // Manual acceptance hook: import a real third-party page folder
                // through the production library and play it. The folder is
                // copied into this test's throwaway library, never into the
                // repository.
                const auto before = WebIds(session);
                session.HandleDroppedFiles({externalPage.wstring()});
                const bool externalImported = Wait([&] {
                    // HasWork also stays true while any display is playing, so
                    // the new library entry is the import-complete signal.
                    return WebIds(session).size() == before.size() + 1;
                }, 30000);
                if (!externalImported) {
                    const auto state = State(session);
                    std::cerr << "FAIL: external import state error="
                              << state.value("error", std::string{})
                              << " library=" << state.value("library", Json::array()).size()
                              << " hasWork=" << session.HasWork() << '\n';
                }
                Expect(externalImported, "the external page folder imports as a web wallpaper");
                const auto after = WebIds(session);
                std::string externalId;
                for (const auto& id : after)
                    if (std::find(before.begin(), before.end(), id) == before.end()) externalId = id;
                Expect(!externalId.empty(), "the imported external page has an id");
                command.id = externalId;
                session.HandlePage(command);
                Expect(Wait([&] {
                    const auto screen = Screen(State(session), display);
                    return screen.value("state", "") == "playing" &&
                        screen.value("wallpaperId", "") == externalId;
                }, 30000), "the external web page starts on the verification desktop");
                Expect(DirectChildren(parent) == 1,
                    "the external web page owns one host window");
            }
            command.id = failingId;
            session.HandlePage(command);
            Expect(Wait([&] {
                const auto screen = Screen(State(session), display);
                return screen.value("state", "") == "failed" &&
                    screen.value("error", "") == "WEBVIEW_NAVIGATION_FAILED";
            }, 15000), "a failed page load is reported instead of playing");
            Expect(DirectChildren(parent) == 1,
                "a failed page keeps its single host window for recovery");
            command.id = goodIds[1];
            session.HandlePage(command);
            lastApplied = goodIds[1];
            Expect(Wait([&] {
                const auto screen = Screen(State(session), display);
                return screen.value("state", "") == "playing" &&
                    screen.value("wallpaperId", "") == goodIds[1];
            }, 20000), "switching to another web wallpaper keeps playing");
            Expect(DirectChildren(parent) == 1,
                "switching web wallpapers reuses the single host window");
            command.action = Action::Pause;
            session.HandlePage(command);
            Expect(Wait([&] { return Screen(State(session), display).value("state", "") == "paused"; }, 5000),
                "a manual pause pauses the web wallpaper");
            session.Shutdown();
            Expect(GetWindow(parent, GW_CHILD) == nullptr,
                "session shutdown releases the web host window");
        }
        {
            Session reopened(GetModuleHandleW(nullptr), options, [](const auto&) {});
            Expect(reopened.Restore(), "reopen the web wallpaper session");
            Expect(Wait([&] {
                const auto screen = Screen(State(reopened), display);
                return screen.value("state", "") == "paused" &&
                    screen.value("wallpaperId", "") == lastApplied;
            }, 20000), "the saved web wallpaper restores paused");
            Expect(DirectChildren(parent) == 1,
                "the restored web wallpaper recreates one host window");
            sillune::ui::WallpaperPageCommand command;
            command.action = Action::Resume;
            command.display = display;
            reopened.HandlePage(command);
            Expect(Wait([&] { return Screen(State(reopened), display).value("state", "") == "playing"; }, 5000),
                "the restored web wallpaper resumes");
            command.action = Action::StopAll;
            reopened.HandlePage(command);
            Expect(Wait([&] {
                return Screen(State(reopened), display).value("state", "") == "stopped" && !reopened.HasWork();
            }, 5000), "stop all releases the web wallpaper");
            reopened.Shutdown();
        }
    } catch (...) {
        DestroyWindow(parent);
        std::error_code ignored;
        fs::remove_all(base, ignored);
        throw;
    }
    DestroyWindow(parent);
    std::error_code ignored;
    fs::remove_all(base, ignored);
    std::cout << "web wallpaper session test passed\n";
    return 0;
}
