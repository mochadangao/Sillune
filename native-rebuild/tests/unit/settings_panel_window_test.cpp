#include "platform/windows/settings_panel/settings_panel_window.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include <windows.h>
#include <objbase.h>
#include <psapi.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

// The native settings panel as a real window: it opens without a browser,
// reports what the pointer and the keyboard operate, shows what the host
// answers, and closes on its close box and on Escape.
namespace {
using namespace sillune::settings_panel;
using sillune::platform::windows::SettingsPanelWindow;
bool passed = true;
void Check(bool ok, const char* reason) {
    if (ok) return;
    passed = false;
    std::cerr << "FAIL: " << reason << '\n';
}

constexpr std::size_t kMaterialIndex = 0;
constexpr std::size_t kSizeIndex = 2;
constexpr std::size_t kNamesIndex = 3;
constexpr std::size_t kResetIndex = 4;
constexpr int kSizeMinimum = 50;
constexpr int kSizeMaximum = 120;

Content Sample() {
    Content content;
    content.title = L"图标收纳";
    Row material;
    material.id = "material";
    material.kind = RowKind::Choice;
    material.label = L"材质";
    material.options = {L"液态玻璃", L"磨砂玻璃"};
    Row section;
    section.kind = RowKind::Section;
    section.label = L"图标";
    Row size;
    size.id = "size";
    size.kind = RowKind::Slider;
    size.label = L"图标大小";
    size.minimum = kSizeMinimum;
    size.maximum = kSizeMaximum;
    size.value = 70;
    size.unit = L"%";
    Row names;
    names.id = "names";
    names.kind = RowKind::Toggle;
    names.label = L"图标名称";
    names.value = 1;
    Row reset;
    reset.id = "reset";
    reset.kind = RowKind::Button;
    reset.label = L"恢复默认设置";
    content.rows = {material, section, size, names, reset};
    return content;
}

void Pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

// The host of the panel under test: it records every change, applies it to
// its own content and answers with Update, as the shell does.
struct Host {
    SettingsPanelWindow panel;
    Content content = Sample();
    std::vector<std::pair<std::string, int>> changes;

    void Changed(const std::string& rowId, int value) {
        changes.emplace_back(rowId, value);
        for (auto& row : content.rows) {
            if (row.id == rowId && row.kind != RowKind::Button) row.value = value;
        }
        panel.Update(content);
    }
    bool Open() {
        return panel.Show(GetModuleHandleW(nullptr), nullptr, {240, 180}, content,
            [this](const std::string& rowId, int value) { Changed(rowId, value); });
    }
    LPARAM At(float x, float y) const {
        const int dpi = static_cast<int>(GetDpiForWindow(panel.Handle()));
        return MAKELPARAM(MulDiv(static_cast<int>(x), dpi, 96), MulDiv(static_cast<int>(y), dpi, 96));
    }
    void Press(float x, float y) { SendMessageW(panel.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, At(x, y)); }
    void Move(float x, float y) { SendMessageW(panel.Handle(), WM_MOUSEMOVE, MK_LBUTTON, At(x, y)); }
    void Release(float x, float y) { SendMessageW(panel.Handle(), WM_LBUTTONUP, 0, At(x, y)); }
    void Click(const Box& box) {
        Press(box.x + box.width / 2, box.y + box.height / 2);
        Release(box.x + box.width / 2, box.y + box.height / 2);
        Pump();
    }
    void Key(WPARAM key) {
        SendMessageW(panel.Handle(), WM_KEYDOWN, key, 0);
        Pump();
    }
    bool Last(const char* rowId, int value) const {
        return !changes.empty() && changes.back().first == rowId && changes.back().second == value;
    }
};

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

// The process's committed private memory, for the cost report below.
double PrivateMegabytes() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
        return 0;
    return static_cast<double>(counters.PrivateUsage) / (1024.0 * 1024.0);
}

double Milliseconds(LARGE_INTEGER from, LARGE_INTEGER to) {
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    return static_cast<double>(to.QuadPart - from.QuadPart) * 1000.0 / static_cast<double>(frequency.QuadPart);
}

// Informational only: how long opening takes and what an open panel costs.
// The first opening also creates the drawing factories the canvases share.
void ReportOpeningCost(Host& host) {
    const double before = PrivateMegabytes();
    LARGE_INTEGER started{}, opened{}, reopened{};
    QueryPerformanceCounter(&started);
    const bool first = host.Open();
    QueryPerformanceCounter(&opened);
    const double open = PrivateMegabytes();
    const bool second = host.Open();
    QueryPerformanceCounter(&reopened);
    Check(first && second, "the panel opens for the cost report");
    std::cout << "settings panel cost: first open " << Milliseconds(started, opened) << " ms, next open "
              << Milliseconds(opened, reopened) << " ms, private memory +" << (open - before) << " MB\n";
    host.panel.Close();
}

void CheckOpening(Host& host, const Layout& layout) {
    Check(host.Open() && host.panel.IsOpen() && IsWindowVisible(host.panel.Handle()), "the panel opens and shows");
    RECT client{};
    GetClientRect(host.panel.Handle(), &client);
    const int dpi = static_cast<int>(GetDpiForWindow(host.panel.Handle()));
    Check(client.right == MulDiv(static_cast<int>(layout.width), dpi, 96) &&
        client.bottom == MulDiv(static_cast<int>(layout.height), dpi, 96), "the window has the size of its rows");
    RECT bounds{};
    GetWindowRect(host.panel.Handle(), &bounds);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(host.panel.Handle(), MONITOR_DEFAULTTONEAREST), &monitor);
    Check(bounds.left >= monitor.rcWork.left && bounds.top >= monitor.rcWork.top &&
        bounds.right <= monitor.rcWork.right && bounds.bottom <= monitor.rcWork.bottom, "the panel lies inside the work area");
    Check(!GetModuleHandleW(L"WebView2Loader.dll"), "opening the panel loads no browser");
    Check(host.changes.empty(), "opening reports no change");
}

void CheckPointer(Host& host, const Layout& layout) {
    host.Click(layout.rows[kNamesIndex].row);
    Check(host.Last("names", 0) && host.changes.size() == 1, "clicking a switched-on toggle reports off");
    host.Click(layout.rows[kNamesIndex].row);
    Check(host.Last("names", 1), "the answered content is what the next click toggles");

    host.Click(layout.rows[kMaterialIndex].options[1]);
    Check(host.Last("material", 1), "an option reports its index");
    const std::size_t afterChoice = host.changes.size();
    host.Click(layout.rows[kMaterialIndex].options[1]);
    Check(host.changes.size() == afterChoice, "the option already chosen reports nothing");

    host.Click(layout.rows[kResetIndex].row);
    Check(host.Last("reset", 1), "a button reports 1");

    const std::size_t beforeDismissedPress = host.changes.size();
    const Box& reset = layout.rows[kResetIndex].row;
    host.Press(reset.x + reset.width / 2, reset.y + reset.height / 2);
    host.Release(reset.x + reset.width / 2, layout.header.y + 4);
    Check(host.changes.size() == beforeDismissedPress, "releasing away from a pressed button reports nothing");
}

void CheckSliderDrag(Host& host, const Layout& layout) {
    const Box& track = layout.rows[kSizeIndex].control;
    const float y = track.y + track.height / 2;
    const std::size_t before = host.changes.size();
    host.Press(track.x + track.width / 2, y);
    host.Move(track.x + track.width, y);
    Check(host.changes.size() == before, "dragging only previews; nothing is reported yet");
    host.Release(track.x + track.width, y);
    Pump();
    Check(host.changes.size() == before + 1 && host.Last("size", kSizeMaximum), "releasing reports the dragged value once");

    host.Press(track.x, y);
    Check(GetCapture() == host.panel.Handle(), "a drag holds the mouse");
    ReleaseCapture();
    Pump();
    Check(host.changes.size() == before + 1, "a drag cut short reports nothing");
    host.Release(track.x, y);
    Check(host.changes.size() == before + 1, "and its late release is ignored");
}

void CheckKeyboard(Host& host) {
    host.Key(VK_TAB);
    host.Key(VK_TAB);
    const std::size_t before = host.changes.size();
    host.Key(VK_LEFT);
    Check(host.changes.size() == before + 1 && host.Last("size", kSizeMaximum - 1), "an arrow key steps the focused slider");
    host.Key(VK_HOME);
    Check(host.Last("size", kSizeMinimum), "Home jumps to the slider's minimum");
    host.Key(VK_LEFT);
    Check(host.changes.size() == before + 2, "a slider at its end reports nothing more");
    host.Key(VK_TAB);
    host.Key(VK_SPACE);
    Check(host.Last("names", 0), "Space operates the focused toggle");
}
// A host whose panel has a search field: what is typed reaches it, and the
// rows it answers with can be clicked.
struct InputHost {
    SettingsPanelWindow panel;
    Content content;
    std::vector<std::pair<std::string, std::wstring>> texts;
    std::vector<std::pair<std::string, int>> changes;

    InputHost() {
        content.title = L"天气";
        Row search;
        search.id = "search";
        search.kind = RowKind::Input;
        search.placeholder = L"搜索城市或区县";
        Row automatic;
        automatic.id = "autoPlace";
        automatic.kind = RowKind::Button;
        automatic.label = L"自动定位";
        content.rows = {search, automatic};
    }
    void Text(const std::string& rowId, const std::wstring& text) {
        texts.emplace_back(rowId, text);
        content.rows[0].text = text;
        content.rows.resize(2);
        if (!text.empty()) {
            Row result;
            result.id = "place:cn-110108";
            result.kind = RowKind::Button;
            result.label = L"海淀区 · 北京市";
            content.rows.push_back(result);
        }
        panel.Update(content);
    }
    bool Open() {
        return panel.Show(GetModuleHandleW(nullptr), nullptr, {240, 180}, content,
            [this](const std::string& rowId, int value) { changes.emplace_back(rowId, value); },
            [this](const std::string& rowId, const std::wstring& text) { Text(rowId, text); });
    }
    HWND Field() const {
        struct Find {
            HWND owner;
            HWND found;
        } find{panel.Handle(), nullptr};
        EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM data) -> BOOL {
            auto* state = reinterpret_cast<Find*>(data);
            if (GetWindow(window, GW_OWNER) != state->owner) return TRUE;
            wchar_t name[16]{};
            GetClassNameW(window, name, 16);
            if (_wcsicmp(name, L"Edit") == 0) state->found = window;
            return TRUE;
        }, reinterpret_cast<LPARAM>(&find));
        return find.found;
    }
};
// The panel is an editor of its widget: the desktop's own restacking, and a
// fullscreen interval that hides the whole desktop layer, must never leave the
// panel below the widgets it was opened over.
namespace layer = sillune::platform::windows::window_layer;
namespace level = sillune::platform::windows::desktop_level;

// A desktop widget fixture: it answers the layer's restack request the way the
// real widget window does.
LRESULT CALLBACK WidgetFixtureProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == level::Message()) {
        if (IsWindowVisible(window)) level::Place(window, false);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

LRESULT CALLBACK PlainFixtureProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    return DefWindowProcW(window, message, wparam, lparam);
}

HWND MakeFixture(const wchar_t* className, RECT bounds, WNDPROC procedure, DWORD exStyle,
                 HWND owner = nullptr) {
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = procedure;
    type.lpszClassName = className;
    RegisterClassExW(&type);
    return CreateWindowExW(exStyle, className, L"settings panel layer fixture",
        WS_POPUP | WS_VISIBLE, bounds.left, bounds.top, bounds.right - bounds.left,
        bounds.bottom - bounds.top, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
}

bool Above(HWND window, HWND other) {
    return window && other && level::Above(window, other);
}

void PumpUntil(unsigned milliseconds) {
    const ULONGLONG deadline = GetTickCount64() + milliseconds;
    do {
        Pump();
        Sleep(5);
    } while (GetTickCount64() < deadline);
}

void CheckPanelAboveWidgets(const std::array<HWND, 3>& widgets, HWND panel, const char* stage) {
    for (const HWND widget : widgets) {
        if (Above(panel, widget)) continue;
        Check(false, stage);
        return;
    }
}

void CheckPanelLayer() {
    layer::Context synthetic;
    layer::contextReader = [&synthetic] { return synthetic; };
    WNDCLASSEXW iconView{};
    iconView.cbSize = sizeof(iconView);
    iconView.hInstance = GetModuleHandleW(nullptr);
    iconView.lpfnWndProc = PlainFixtureProcedure;
    iconView.lpszClassName = L"SHELLDLL_DefView";
    RegisterClassExW(&iconView);
    HWND host = MakeFixture(L"SilluneSettingsLayerHost", {80, 80, 1080, 760},
        PlainFixtureProcedure, WS_EX_TOOLWINDOW);
    Check(host != nullptr && CreateWindowExW(0, L"SHELLDLL_DefView", L"", WS_CHILD | WS_VISIBLE,
        0, 0, 1000, 680, host, nullptr, GetModuleHandleW(nullptr), nullptr) != nullptr,
        "create the settings panel's desktop host");
    // Put the stand-in host where Explorer's desktop host sits, so that the
    // layer's "bottom of the normal band" is directly above it.
    SetWindowPos(host, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    const std::array<HWND, 3> widgets{
        MakeFixture(L"SilluneNativeDesktopWidget", {120, 160, 460, 420}, WidgetFixtureProcedure, WS_EX_TOOLWINDOW),
        MakeFixture(L"SilluneNativeDesktopWidget", {500, 160, 840, 420}, WidgetFixtureProcedure, WS_EX_TOOLWINDOW),
        MakeFixture(L"SilluneNativeDesktopWidget", {880, 160, 1060, 420}, WidgetFixtureProcedure, WS_EX_TOOLWINDOW)};
    bool registered = true;
    for (const HWND widget : widgets) registered = layer::Register(widget, layer::Kind::Desktop) && registered;
    Check(registered, "register the desktop widget fixtures");

    SettingsPanelWindow panel;
    Content content = Sample();
    const bool opened = panel.Show(GetModuleHandleW(nullptr), widgets[1], {540, 190},
        content, [](const std::string&, int) {});
    Check(opened && IsWindowVisible(panel.Handle()), "the panel opens over a desktop widget");
    Pump();
    CheckPanelAboveWidgets(widgets, panel.Handle(), "a fresh panel opens above every widget");

    // Clicking elsewhere on the desktop: the host takes the foreground and the
    // layer restacks every widget under the same application ceiling.
    level::Watcher watcher;
    Check(watcher.Start(GetModuleHandleW(nullptr)), "start the desktop level watcher");
    // The reported case is the desktop in front with no application window
    // above the layer; keep that part of the environment deterministic.
    layer::applicationCeiling = [] { return static_cast<HWND>(nullptr); };
    level::Watcher::ForegroundChanged(host);
    PumpUntil(200);
    level::RequestAll(true);
    PumpUntil(200);
    CheckPanelAboveWidgets(widgets, panel.Handle(), "a desktop click keeps the panel above every widget");

    // A fullscreen application hides the whole desktop family, the panel with
    // it. When the user comes back, both must return with the panel on top of
    // its widget rather than buried at the bottom of the band.
    synthetic.foreignForeground = true;
    synthetic.fullscreen = {{0, 0, 1920, 1080}};
    synthetic.exclusive = true;
    layer::Refresh();
    Pump();
    Check(!IsWindowVisible(panel.Handle()), "fullscreen suppression hides the settings panel");
    // The desktop has the foreground again when the display is available; the
    // restore is synchronous, so no queued restack can mask the panel's place.
    synthetic = {};
    level::foregroundDesktop = host;
    layer::Refresh();
    Check(IsWindowVisible(panel.Handle()), "leaving fullscreen restores the settings panel");
    CheckPanelAboveWidgets(widgets, panel.Handle(), "the restored panel is above every widget again");
    level::RequestAll(true);
    PumpUntil(300);
    CheckPanelAboveWidgets(widgets, panel.Handle(), "a desktop restack keeps the restored panel on top");

    // A restack computed while the panel was hidden can leave it under the
    // layer, which is what a desktop click used to expose. The panel takes
    // part in the restack request and returns above its widget.
    SetWindowPos(panel.Handle(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Pump();
    level::RequestAll(true);
    PumpUntil(200);
    CheckPanelAboveWidgets(widgets, panel.Handle(), "a restack request lifts the panel back above every widget");

    // The panel follows its widget when that widget is restacked after another
    // desktop component was clicked.
    for (std::size_t index = 0; index < widgets.size(); ++index) {
        SendMessageW(widgets[index], WM_MOUSEACTIVATE, reinterpret_cast<WPARAM>(widgets[index]),
            MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN));
        level::Select(widgets[index]);
        PumpUntil(50);
        CheckPanelAboveWidgets(widgets, panel.Handle(), "selecting any widget keeps the panel above it");
    }

    panel.Close();
    watcher.Stop();
    layer::contextReader = {};
    for (const HWND widget : widgets) DestroyWindow(widget);
    DestroyWindow(host);
}
}  // namespace

// The shell's UI thread is a COM apartment; the canvas the panel draws with needs one.
struct Apartment {
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() {
        if (SUCCEEDED(initialized)) CoUninitialize();
    }
};

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // Declared first, so it outlives the panel and its canvas.
    const Apartment apartment;
    Check(SUCCEEDED(apartment.initialized), "UI thread COM apartment");
    Host host;
    const Layout layout = Arrange(host.content);
    host.panel.Update(host.content);
    Check(!host.panel.IsOpen() && !host.panel.Handle(), "updating a closed panel opens nothing");

    ReportOpeningCost(host);
    CheckOpening(host, layout);
    CheckPointer(host, layout);
    CheckSliderDrag(host, layout);
    CheckKeyboard(host);

    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    const auto screenshot = std::filesystem::path(executable).parent_path() / L"verification" / L"settings-panel" / L"panel.bmp";
    SaveScreenshot(host.panel.Handle(), screenshot);

    host.Key(VK_ESCAPE);
    Check(!host.panel.IsOpen() && !host.panel.Handle(), "Escape closes the panel");
    Check(host.Open(), "a closed panel opens again");
    host.Click(layout.close);
    Check(!host.panel.IsOpen(), "the close box closes the panel");
    Check(host.Open(), "and it opens once more");
    host.panel.Close();
    Check(!host.panel.IsOpen(), "the host can close it");

    // A panel with a text field: the field is a real edit control the shell's
    // IME and clipboard work in, and it reports what was typed.
    {
        InputHost input;
        Check(input.Open() && input.panel.IsOpen(), "a panel with a text field opens");
        const HWND field = input.Field();
        Check(field && IsWindowVisible(field), "the input row gets a real edit field");
        RECT fieldBounds{};
        GetWindowRect(field, &fieldBounds);
        RECT panelBounds{};
        GetWindowRect(input.panel.Handle(), &panelBounds);
        Check(fieldBounds.left >= panelBounds.left && fieldBounds.right <= panelBounds.right &&
            fieldBounds.top >= panelBounds.top && fieldBounds.bottom <= panelBounds.bottom,
            "the field sits inside the panel");

        SetWindowTextW(field, L"海淀");
        Pump();
        Check(input.texts.size() == 1 && input.texts[0].first == "search" && input.texts[0].second == L"海淀",
            "what is typed is reported with its row id");
        // Tab leaves the field for the panel's rows instead of staying in it.
        SetFocus(field);
        SendMessageW(field, WM_KEYDOWN, VK_TAB, 0);
        Check(GetFocus() == input.panel.Handle(), "Tab leaves the field for the panel");
        const Layout answered = Arrange(input.content);
        Check(answered.rows.size() == 3, "the answer's result row joined the panel");
        const Box& result = answered.rows[2].row;
        const int dpi = static_cast<int>(GetDpiForWindow(input.panel.Handle()));
        const LPARAM at = MAKELPARAM(MulDiv(static_cast<int>(result.x + result.width / 2), dpi, 96),
            MulDiv(static_cast<int>(result.y + result.height / 2), dpi, 96));
        SendMessageW(input.panel.Handle(), WM_LBUTTONDOWN, MK_LBUTTON, at);
        SendMessageW(input.panel.Handle(), WM_LBUTTONUP, 0, at);
        Pump();
        Check(input.changes.size() == 1 && input.changes[0].first == "place:cn-110108" &&
            input.changes[0].second == 1, "a result row reports the place it names");

        // The field owns the keyboard while focused; Escape there closes the panel.
        SetFocus(field);
        SendMessageW(field, WM_KEYDOWN, VK_ESCAPE, 0);
        Pump();
        Check(!input.panel.IsOpen() && !IsWindow(field), "Escape in the field closes the panel and the field with it");
    }

    // Clicking away from the panel posts its dismissal (the outside-click
    // hook does this for a click on the desktop or another window).
    {
        Host away;
        Check(away.Open() && away.panel.IsOpen(), "a panel opens for the dismissal check");
        PostMessageW(away.panel.Handle(), SettingsPanelWindow::DismissMessage, 0, 0);
        Pump();
        Check(!away.panel.IsOpen() && !away.panel.Handle(), "clicking outside dismisses the panel");
        Check(away.Open() && away.panel.IsOpen(), "a dismissed panel opens again");
    }

    CheckPanelLayer();

    if (passed) std::cout << "PASS settings panel window: pointer, slider drag, keyboard, close; screenshot="
                          << screenshot.u8string() << '\n';
    return passed ? 0 : 1;
}
