#include "apps/shell/desktop_application.h"
#include "apps/shell/organizer_settings_panel.h"
#include "core/organizer/organizer_store.h"
#include "core/settings_panel/settings_panel.h"
#include "platform/windows/local_settings_file_store.h"
#include <filesystem>
#include <iostream>
#include <string>

// 打开设置 on an organizer window, in the whole application: a native panel
// opens, no manager window and no browser is started, and what is operated in
// the panel reaches the organizer and is saved.
namespace {
using namespace sillune;
constexpr wchar_t kOrganizerTitle[] = L"Sillune 图标收纳";
constexpr wchar_t kPanelClass[] = L"SilluneSettingsPanel";
constexpr UINT kOpenSettingsCommand = 11;
constexpr ULONGLONG kScenarioDeadlineMilliseconds = 20000;
constexpr UINT kTickMilliseconds = 40;

bool passed = true;
void Check(bool ok, const char* reason) {
    if (ok) return;
    passed = false;
    std::cerr << "FAIL: " << reason << '\n';
}

struct WindowSearch {
    bool byTitle = false;
    const wchar_t* name = nullptr;
    HWND found = nullptr;
};
HWND OwnWindow(bool byTitle, const wchar_t* name) {
    WindowSearch search{byTitle, name, nullptr};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM context) -> BOOL {
        auto& wanted = *reinterpret_cast<WindowSearch*>(context);
        wchar_t text[96]{};
        if (wanted.byTitle) GetWindowTextW(window, text, 96);
        else GetClassNameW(window, text, 96);
        if (std::wstring(text) == wanted.name) wanted.found = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

enum class Stage { WaitingForOrganizer, WaitingForPanel, NamesOff, Frosted, SmallestIcons, Closing, Done };

struct Scenario {
    shell::DesktopApplication* app = nullptr;
    Stage stage = Stage::WaitingForOrganizer;
    ULONGLONG deadline = 0;
    HWND panel = nullptr;
    settings_panel::Content content;
    settings_panel::Layout layout;
    bool namesOff = false, frosted = false, smallestIcons = false;

    // The organizer answers every applied setting with its state.
    void Message(const std::wstring& text) {
        if (text.find(L"\"type\":\"organizer-state\"") == std::wstring::npos) return;
        namesOff = text.find(L"\"showNames\":false") != std::wstring::npos;
        frosted = text.find(L"\"material\":\"frosted-glass\"") != std::wstring::npos;
        smallestIcons = text.find(L"\"iconScale\":50") != std::wstring::npos;
    }
    std::size_t RowIndex(const char* id) const {
        for (std::size_t index = 0; index < content.rows.size(); ++index) {
            if (content.rows[index].id == id) return index;
        }
        Check(false, "the panel has the expected row");
        return 0;
    }
    LPARAM At(float x, float y) const {
        const int dpi = static_cast<int>(GetDpiForWindow(panel));
        return MAKELPARAM(MulDiv(static_cast<int>(x), dpi, 96), MulDiv(static_cast<int>(y), dpi, 96));
    }
    void Click(float x, float y) const {
        SendMessageW(panel, WM_LBUTTONDOWN, MK_LBUTTON, At(x, y));
        SendMessageW(panel, WM_LBUTTONUP, 0, At(x, y));
    }
    void ClickCenter(const settings_panel::Box& box) const { Click(box.x + box.width / 2, box.y + box.height / 2); }

    void Tick() {
        if (GetTickCount64() > deadline) {
            Check(false, "organizer settings scenario deadline");
            app->Exit();
            return;
        }
        if (stage == Stage::WaitingForOrganizer) {
            const HWND organizer = OwnWindow(true, kOrganizerTitle);
            if (!organizer || !IsWindowVisible(organizer)) return;
            PostMessageW(organizer, WM_COMMAND, kOpenSettingsCommand, 0);
            stage = Stage::WaitingForPanel;
        } else if (stage == Stage::WaitingForPanel) {
            panel = OwnWindow(false, kPanelClass);
            if (!panel || !IsWindowVisible(panel)) return;
            Check(!app->ManagerHandle(), "打开设置 opens no manager window");
            Check(!GetModuleHandleW(L"WebView2Loader.dll"), "and loads no browser");
            // Row order and geometry do not depend on the values shown.
            content = shell::OrganizerSettingsContent(LR"({"type":"organizer-state"})", false);
            layout = settings_panel::Arrange(content);
            ClickCenter(layout.rows[RowIndex("showNames")].row);
            stage = Stage::NamesOff;
        } else if (stage == Stage::NamesOff) {
            if (!namesOff) return;
            ClickCenter(layout.rows[RowIndex("material")].options[1]);
            stage = Stage::Frosted;
        } else if (stage == Stage::Frosted) {
            if (!frosted) return;
            const auto& track = layout.rows[RowIndex("iconScale")].control;
            Click(track.x, track.y + track.height / 2);
            stage = Stage::SmallestIcons;
        } else if (stage == Stage::SmallestIcons) {
            if (!smallestIcons) return;
            SendMessageW(panel, WM_KEYDOWN, VK_ESCAPE, 0);
            stage = Stage::Closing;
        } else if (stage == Stage::Closing) {
            Check(!OwnWindow(false, kPanelClass), "Escape closes the panel");
            Check(!app->ManagerHandle() && !GetModuleHandleW(L"WebView2Loader.dll"),
                "changing settings in the panel never starts the manager");
            stage = Stage::Done;
            app->Exit();
        }
    }
};
Scenario* scenario = nullptr;
void CALLBACK Tick(HWND, UINT, UINT_PTR, DWORD) {
    if (scenario) scenario->Tick();
}

auto LoadOrganizer(const std::string& path) {
    platform::windows::LocalSettingsFileStore files;
    organizer::Store store(files, [](std::string_view text) { return std::string(text); });
    return store.Load(path);
}
}  // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    const auto root = std::filesystem::path(executable).parent_path() / L"desktop-organizer-settings-artifacts" /
        std::to_wstring(GetCurrentProcessId());
    std::filesystem::create_directories(root);

    shell::DesktopApplicationOptions options;
    options.clockPreferencesPath = (root / L"clock.json").u8string();
    options.calendarPreferencesPath = (root / L"calendar.json").u8string();
    options.organizerPreferencesPath = (root / L"organizer.json").u8string();
    {
        // An organizer window that is already on the desktop when the shell starts.
        platform::windows::LocalSettingsFileStore files;
        organizer::Store store(files, [](std::string_view text) { return std::string(text); });
        auto fixture = organizer::Defaults();
        fixture.collections[0].enabled = true;
        fixture.collections[0].bounds = organizer::Bounds{80, 80, 320, 420};
        // The opposite of what the scenario chooses, so each saved value proves a change.
        fixture.collections[0].frosted = false;
        fixture.collections[0].showNames = true;
        Check(store.Save(options.organizerPreferencesPath, fixture), "enabled organizer fixture saved");
    }
    Scenario state;
    options.verification = true;
    // The tray-only start: nothing may open the manager unless a setting asks for it.
    options.startHidden = true;
    options.onMessage = [&state](const std::wstring& message) { state.Message(message); };
    const std::string organizerPath = options.organizerPreferencesPath;

    shell::DesktopApplication app(GetModuleHandleW(nullptr), std::move(options));
    state.app = &app;
    state.deadline = GetTickCount64() + kScenarioDeadlineMilliseconds;
    scenario = &state;
    const UINT_PTR timer = SetTimer(nullptr, 0, kTickMilliseconds, Tick);
    Check(timer != 0, "organizer settings scenario timer");
    const int exitCode = app.Run();
    KillTimer(nullptr, timer);
    scenario = nullptr;

    Check(exitCode == 0 && state.stage == Stage::Done, "the scenario ran to its end");
    const auto saved = LoadOrganizer(organizerPath);
    Check(saved.state == organizer::LoadState::Loaded, "organizer settings were saved");
    if (saved.state == organizer::LoadState::Loaded) {
        const auto& collection = saved.value.collections[0];
        Check(!collection.showNames, "the panel's toggle was saved");
        Check(collection.frosted, "the panel's material choice was saved");
        Check(collection.iconScale == 50, "the panel's slider was saved");
    }
    if (passed) std::cout << "PASS organizer settings: native panel, no manager, no browser, settings saved\n";
    return passed ? 0 : 1;
}
