#include "platform/windows/webview_page_window.h"
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>

// A manager window the user closes lingers hidden: it comes back at once
// without loading the page again, and is destroyed when its time is up.
namespace {
using sillune::platform::windows::WebViewPageWindow;
constexpr unsigned kLingerMilliseconds = 700;
constexpr ULONGLONG kScenarioDeadlineMilliseconds = 25000;
constexpr UINT kTickMilliseconds = 25;

bool passed = true;
void Check(bool ok, const char* reason) {
    if (ok) return;
    passed = false;
    std::cerr << "FAIL: " << reason << '\n';
}

enum class Stage { WaitingForPage, ClosedOnce, Reopened, ClosedForGood };

struct Scenario {
    WebViewPageWindow* window = nullptr;
    Stage stage = Stage::WaitingForPage;
    int readyCommands = 0;
    std::vector<bool> lingerEvents;
    ULONGLONG deadline = 0, finalCloseAt = 0, runEndedAt = 0;

    void Tick() {
        if (GetTickCount64() > deadline) {
            Check(false, "linger scenario deadline");
            // The host's own close never lingers, so this always ends Run.
            window->RequestClose();
            return;
        }
        const HWND manager = window->Handle();
        if (stage == Stage::WaitingForPage) {
            if (!readyCommands || !manager || !IsWindowVisible(manager)) return;
            PostMessageW(manager, WM_CLOSE, 0, 0);
            stage = Stage::ClosedOnce;
            return;
        }
        if (stage == Stage::ClosedOnce) {
            if (!window->Lingering()) return;
            Check(manager != nullptr && !IsWindowVisible(manager), "a closed manager stays alive but hidden");
            Check(lingerEvents == std::vector<bool>({true}), "the host is told once that lingering began");
            window->Present();
            stage = Stage::Reopened;
            return;
        }
        if (stage == Stage::Reopened) {
            Check(manager != nullptr && IsWindowVisible(manager) && !window->Lingering(),
                "presenting a lingering manager shows the same window again");
            Check(lingerEvents == std::vector<bool>({true, false}), "the host is told that lingering ended");
            PostMessageW(manager, WM_CLOSE, 0, 0);
            finalCloseAt = GetTickCount64();
            stage = Stage::ClosedForGood;
        }
    }
};

Scenario* scenario = nullptr;
void CALLBACK Tick(HWND, UINT, UINT_PTR, DWORD) {
    if (scenario) scenario->Tick();
}
}  // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WebViewPageWindow window;
    Scenario state;
    state.window = &window;
    state.deadline = GetTickCount64() + kScenarioDeadlineMilliseconds;
    scenario = &state;
    window.ConfigureLinger([&state](bool lingering) { state.lingerEvents.push_back(lingering); }, kLingerMilliseconds);
    const UINT_PTR timer = SetTimer(nullptr, 0, kTickMilliseconds, Tick);
    Check(timer != 0, "linger scenario timer");
    const int exitCode = window.Run(GetModuleHandleW(nullptr), [&state](sillune::ui::PageCommand command) {
        if (command == sillune::ui::PageCommand::Ready) ++state.readyCommands;
        return std::wstring(L"{\"version\":1,\"type\":\"settings\",\"clock\":{\"enabled\":false,\"style\":\"mond\"},\"saved\":true}");
    }, true);
    state.runEndedAt = GetTickCount64();
    KillTimer(nullptr, timer);
    scenario = nullptr;

    Check(exitCode == 0, "the lingering manager ends Run cleanly");
    Check(state.stage == Stage::ClosedForGood, "the scenario reached its final close");
    Check(state.readyCommands == 1, "reopening a lingering manager does not load the page again");
    Check(state.lingerEvents == std::vector<bool>({true, false, true}), "every linger change reached the host");
    const ULONGLONG lingered = state.runEndedAt - state.finalCloseAt;
    Check(state.finalCloseAt != 0 && lingered + kTickMilliseconds >= kLingerMilliseconds,
        "a manager that is not reopened is destroyed only after its linger time");
    Check(!window.Handle() && !window.Lingering(), "nothing of the manager remains after Run");
    if (passed) std::cout << "PASS manager linger: hidden on close, same page on reopen, destroyed after "
                          << lingered << " ms\n";
    return passed ? 0 : 1;
}
