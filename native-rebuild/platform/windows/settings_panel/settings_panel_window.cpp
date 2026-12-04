#include "platform/windows/settings_panel/settings_panel_window.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace sillune::platform::windows {
namespace {
using settings_panel::Box;
using settings_panel::Content;
using settings_panel::Layout;
using settings_panel::Row;
using settings_panel::RowBox;
using settings_panel::RowKind;
using settings_panel::Target;

constexpr wchar_t kClassName[] = L"SilluneSettingsPanel";
// Screen pixels at 96 DPI between the anchor and the panel, and between the
// panel and the edge of the work area.
constexpr int kAnchorGap = 12;
constexpr int kWorkAreaMargin = 8;

// The dark surface the native menus and the control center use.
constexpr std::uint32_t kPanelColor = 0x1e1e22;
constexpr std::uint32_t kLight = 0xffffff;
constexpr std::uint32_t kFocusColor = 0x8ea5ff;
constexpr float kPanelRadius = 18;
constexpr float kBorderAlpha = .10f;
constexpr float kRowRadius = 12;
constexpr float kRowAlpha = .06f;
constexpr float kHoverAlpha = .11f;
constexpr float kPressedAlpha = .16f;
constexpr float kSecondaryAlpha = .62f;
constexpr float kTitleSize = 15;
constexpr float kLabelSize = 13;
constexpr float kSmallSize = 12;
constexpr float kLabelInset = 12;
constexpr float kTitleInset = 16;
constexpr float kSwitchOffAlpha = .22f;
constexpr float kKnobInset = 3;
constexpr float kTrackThickness = 4;
constexpr float kTrackAlpha = .18f;
constexpr float kSliderKnobSize = 16;
constexpr float kValueGap = 8;
constexpr float kChoiceRadius = 8;
constexpr float kChoiceAlpha = .08f;
constexpr float kChoiceSelectedInset = 2;
constexpr float kCloseGlyphInset = 9;
constexpr float kCloseGlyphThickness = 1.6f;
constexpr float kFocusThickness = 2;

WidgetRect ToRect(const Box& box) {
    return {box.x, box.y, box.width, box.height};
}

// What the pointer and the keyboard currently do to the rows.
struct Interaction {
    Target hovered;
    std::optional<Target> pressed;
    // The row keyboard focus is on, shown only once a key moved it.
    std::optional<std::size_t> focus;
    bool IsHovered(const Target& target) const { return hovered == target; }
    bool IsPressed(const Target& target) const { return pressed && *pressed == target; }
};

Target RowTarget(std::size_t row, int option = -1) {
    Target target;
    target.part = Target::Part::Row;
    target.row = row;
    target.option = option;
    return target;
}

void DrawHeader(WidgetCanvas& canvas, const Content& content, const Layout& layout, const Interaction& interaction) {
    const WidgetRect title{kTitleInset, layout.header.y, layout.header.width - kTitleInset, layout.header.height};
    canvas.Text(content.title, title, kTitleSize, kLight, 1, true);
    Target close;
    close.part = Target::Part::Close;
    if (interaction.IsPressed(close)) canvas.Ellipse(ToRect(layout.close), kLight, kPressedAlpha);
    else if (interaction.IsHovered(close)) canvas.Ellipse(ToRect(layout.close), kLight, kHoverAlpha);
    const float left = layout.close.x + kCloseGlyphInset, right = layout.close.x + layout.close.width - kCloseGlyphInset;
    const float top = layout.close.y + kCloseGlyphInset, bottom = layout.close.y + layout.close.height - kCloseGlyphInset;
    canvas.Line(left, top, right, bottom, kLight, kSecondaryAlpha, kCloseGlyphThickness);
    canvas.Line(left, bottom, right, top, kLight, kSecondaryAlpha, kCloseGlyphThickness);
}

void DrawLabel(WidgetCanvas& canvas, const Row& row, const RowBox& box, float width) {
    canvas.Text(row.label, {box.row.x + kLabelInset, box.row.y, width, box.row.height}, kLabelSize, kLight);
}

void DrawToggle(WidgetCanvas& canvas, const Row& row, const RowBox& box, std::uint32_t accent) {
    DrawLabel(canvas, row, box, box.control.x - box.row.x - 2 * kLabelInset);
    const bool on = row.value != 0;
    const float radius = box.control.height / 2;
    if (on) canvas.Rounded(ToRect(box.control), radius, accent);
    else canvas.Rounded(ToRect(box.control), radius, kLight, kSwitchOffAlpha);
    const float knob = box.control.height - 2 * kKnobInset;
    const float knobLeft = on ? box.control.x + box.control.width - kKnobInset - knob : box.control.x + kKnobInset;
    canvas.Ellipse({knobLeft, box.control.y + kKnobInset, knob, knob}, kLight);
}

void DrawSlider(WidgetCanvas& canvas, const Row& row, const RowBox& box, std::uint32_t accent) {
    DrawLabel(canvas, row, box, box.control.x - box.row.x - 2 * kLabelInset);
    const float trackTop = box.control.y + (box.control.height - kTrackThickness) / 2;
    const float filled = box.control.width * settings_panel::SliderFraction(row);
    canvas.Rounded({box.control.x, trackTop, box.control.width, kTrackThickness}, kTrackThickness / 2, kLight, kTrackAlpha);
    canvas.Rounded({box.control.x, trackTop, filled, kTrackThickness}, kTrackThickness / 2, accent);
    const float knobTop = box.control.y + (box.control.height - kSliderKnobSize) / 2;
    canvas.Ellipse({box.control.x + filled - kSliderKnobSize / 2, knobTop, kSliderKnobSize, kSliderKnobSize}, kLight);
    const float valueLeft = box.control.x + box.control.width + kValueGap;
    const WidgetRect value{valueLeft, box.row.y, box.row.x + box.row.width - kLabelInset - valueLeft, box.row.height};
    canvas.Text(std::to_wstring(row.value) + row.unit, value, kSmallSize, kLight, kSecondaryAlpha, false, WidgetTextAlign::Right);
}

void DrawChoice(WidgetCanvas& canvas, const Row& row, const RowBox& box, std::size_t index,
    const Interaction& interaction, std::uint32_t accent) {
    DrawLabel(canvas, row, box, box.control.x - box.row.x - 2 * kLabelInset);
    canvas.Rounded(ToRect(box.control), kChoiceRadius, kLight, kChoiceAlpha);
    for (std::size_t option = 0; option < box.options.size() && option < row.options.size(); ++option) {
        const Box& area = box.options[option];
        const WidgetRect inner{area.x + kChoiceSelectedInset, area.y + kChoiceSelectedInset,
            area.width - 2 * kChoiceSelectedInset, area.height - 2 * kChoiceSelectedInset};
        const bool selected = static_cast<int>(option) == row.value;
        if (selected) canvas.Rounded(inner, kChoiceRadius - kChoiceSelectedInset, accent);
        else if (interaction.IsHovered(RowTarget(index, static_cast<int>(option))))
            canvas.Rounded(inner, kChoiceRadius - kChoiceSelectedInset, kLight, kHoverAlpha);
        canvas.Text(row.options[option], ToRect(area), kSmallSize, kLight, selected ? 1 : kSecondaryAlpha,
            selected, WidgetTextAlign::Center);
    }
}

void DrawRow(WidgetCanvas& canvas, const Row& row, const RowBox& box, std::size_t index,
    const Interaction& interaction, std::uint32_t accent) {
    if (row.kind == RowKind::Section) {
        canvas.Text(row.label, {box.row.x + kLabelInset, box.row.y, box.row.width - kLabelInset, box.row.height},
            kSmallSize, kLight, kSecondaryAlpha);
        return;
    }
    // A button and a toggle answer over their whole row, so the row shows it.
    const bool wholeRow = row.kind == RowKind::Button || row.kind == RowKind::Toggle;
    const Target self = RowTarget(index);
    float alpha = kRowAlpha;
    if (wholeRow && interaction.IsPressed(self)) alpha = kPressedAlpha;
    else if (wholeRow && interaction.IsHovered(self)) alpha = kHoverAlpha;
    canvas.Rounded(ToRect(box.row), kRowRadius, kLight, alpha);
    if (row.kind == RowKind::Toggle) DrawToggle(canvas, row, box, accent);
    else if (row.kind == RowKind::Slider) DrawSlider(canvas, row, box, accent);
    else if (row.kind == RowKind::Choice) DrawChoice(canvas, row, box, index, interaction, accent);
    else canvas.Text(row.label, ToRect(box.row), kLabelSize, kLight, 1, false, WidgetTextAlign::Center);
    if (interaction.focus && *interaction.focus == index) {
        const float underline = box.row.y + box.row.height - kFocusThickness;
        canvas.Line(box.row.x + kRowRadius, underline, box.row.x + box.row.width - kRowRadius, underline,
            kFocusColor, 1, kFocusThickness);
    }
}

void DrawPanel(WidgetCanvas& canvas, const Content& content, const Layout& layout, const Interaction& interaction,
    std::uint32_t accent) {
    // A one pixel lighter rim keeps the dark panel apart from a dark wallpaper.
    canvas.Rounded({0, 0, layout.width, layout.height}, kPanelRadius, kLight, kBorderAlpha);
    canvas.Rounded({1, 1, layout.width - 2, layout.height - 2}, kPanelRadius - 1, kPanelColor);
    DrawHeader(canvas, content, layout, interaction);
    const std::size_t count = std::min(content.rows.size(), layout.rows.size());
    for (std::size_t index = 0; index < count; ++index)
        DrawRow(canvas, content.rows[index], layout.rows[index], index, interaction, accent);
}

int StepFor(WPARAM key) {
    if (key == VK_LEFT || key == VK_DOWN) return -1;
    if (key == VK_RIGHT || key == VK_UP) return 1;
    return 0;
}
}  // namespace

struct SettingsPanelWindow::Impl {
    HWND window = nullptr;
    Content content;
    Layout layout;
    ChangeHandler changed;
    Interaction interaction;
    std::unique_ptr<WidgetCanvas> canvas;
    LayeredSurface surface;
    WidgetBitmap lastFrame;
    std::uint32_t accent = 0;
    bool trackingLeave = false;
    // The slider being dragged: its row id, the value under the pointer and
    // the value the host last confirmed. The dragged value reaches the host
    // only when the button is released; a drag that is cut short restores the
    // confirmed one.
    std::string draggedRow;
    int draggedValue = 0;
    int draggedConfirmed = 0;

    ~Impl() { Destroy(); }

    unsigned Dpi() const { return window ? GetDpiForWindow(window) : GetDpiForSystem(); }
    int Pixels(float dip) const { return static_cast<int>(std::lround(dip * static_cast<float>(Dpi()) / 96.f)); }

    void Destroy() {
        if (!window) return;
        const HWND closing = std::exchange(window, nullptr);
        DestroyWindow(closing);
    }

    Row* DraggedRow() {
        if (draggedRow.empty()) return nullptr;
        for (auto& row : content.rows) {
            if (row.id == draggedRow && row.kind == RowKind::Slider) return &row;
        }
        return nullptr;
    }

    // The dragged slider shows the value under the pointer, whatever the host
    // last reported for it.
    void SetContent(Content next) {
        content = std::move(next);
        if (Row* dragged = DraggedRow()) {
            draggedConfirmed = dragged->value;
            dragged->value = draggedValue;
        } else {
            draggedRow.clear();
        }
        layout = settings_panel::Arrange(content);
        if (interaction.focus && *interaction.focus >= content.rows.size()) interaction.focus.reset();
    }

    // Keeps the panel's top-left where it is unless that would leave the work area.
    void Place(POINT topLeft) {
        const int width = Pixels(layout.width), height = Pixels(layout.height);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromPoint(topLeft, MONITOR_DEFAULTTONEAREST), &monitor)) {
            const int margin = Pixels(static_cast<float>(kWorkAreaMargin));
            const LONG maxLeft = monitor.rcWork.right - margin - width, maxTop = monitor.rcWork.bottom - margin - height;
            topLeft.x = std::max(monitor.rcWork.left + margin, std::min(topLeft.x, maxLeft));
            topLeft.y = std::max(monitor.rcWork.top + margin, std::min(topLeft.y, maxTop));
        }
        SetWindowPos(window, nullptr, topLeft.x, topLeft.y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    bool Render() {
        if (!window || !canvas) return false;
        if (!canvas->Begin(layout.width, layout.height, Dpi())) return false;
        DrawPanel(*canvas, content, layout, interaction, accent);
        WidgetBitmap frame;
        if (!canvas->Finish(frame)) return false;
        lastFrame = std::move(frame);
        return surface.Present(window, lastFrame);
    }

    POINT TopLeft() const {
        RECT bounds{};
        GetWindowRect(window, &bounds);
        return {bounds.left, bounds.top};
    }

    void Update(Content next) {
        if (!window) return;
        const float width = layout.width, height = layout.height;
        SetContent(std::move(next));
        if (layout.width != width || layout.height != height) Place(TopLeft());
        Render();
    }

    Target TargetAt(LPARAM position) const {
        const float scale = 96.f / static_cast<float>(Dpi());
        const float x = static_cast<float>(GET_X_LPARAM(position)) * scale;
        const float y = static_cast<float>(GET_Y_LPARAM(position)) * scale;
        return settings_panel::HitTest(content, layout, x, y);
    }

    float PointerX(LPARAM position) const {
        return static_cast<float>(GET_X_LPARAM(position)) * 96.f / static_cast<float>(Dpi());
    }

    // The handler may update or close this panel before it returns.
    void Report(const std::string& rowId, int value) {
        const ChangeHandler handler = changed;
        if (handler) handler(rowId, value);
    }

    void BeginSliderDrag(std::size_t rowIndex, float x) {
        const Row& row = content.rows[rowIndex];
        draggedRow = row.id;
        draggedConfirmed = row.value;
        DragSliderTo(x);
    }

    void DragSliderTo(float x) {
        Row* row = DraggedRow();
        if (!row) return;
        const std::size_t rowIndex = static_cast<std::size_t>(row - content.rows.data());
        draggedValue = settings_panel::SliderValueAt(*row, layout.rows[rowIndex], x);
        row->value = draggedValue;
        Render();
    }

    // The drag ended without a release over the panel (another window took the
    // mouse): the slider goes back to what the host last confirmed.
    void CancelSliderDrag() {
        if (Row* row = DraggedRow()) row->value = draggedConfirmed;
        draggedRow.clear();
    }

    void PointerDown(LPARAM position) {
        const Target target = TargetAt(position);
        interaction.focus.reset();
        if (target.part == Target::Part::Header) {
            // The system's own move loop; it ends with the button release.
            ReleaseCapture();
            SendMessageW(window, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return;
        }
        if (target.part == Target::Part::None) return;
        interaction.pressed = target;
        SetCapture(window);
        const bool onSlider = target.part == Target::Part::Row && content.rows[target.row].kind == RowKind::Slider;
        if (onSlider) BeginSliderDrag(target.row, PointerX(position));
        else Render();
    }

    void PointerMove(LPARAM position) {
        if (!trackingLeave) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            trackingLeave = TrackMouseEvent(&track) != FALSE;
        }
        if (!draggedRow.empty()) {
            DragSliderTo(PointerX(position));
            return;
        }
        const Target target = TargetAt(position);
        if (target == interaction.hovered) return;
        interaction.hovered = target;
        Render();
    }

    void PointerUp(LPARAM position) {
        if (!interaction.pressed) return;
        const Target pressed = *interaction.pressed;
        // Taken before the capture goes: releasing it reports a capture change,
        // which would otherwise read as a drag cut short.
        const std::string sliderRow = std::exchange(draggedRow, {});
        const int sliderValue = draggedValue;
        interaction.pressed.reset();
        if (GetCapture() == window) ReleaseCapture();
        if (!sliderRow.empty()) {
            if (sliderValue != draggedConfirmed) Report(sliderRow, sliderValue);
            return;
        }
        const bool released = TargetAt(position) == pressed;
        Render();
        if (released) Activate(pressed);
    }

    void Activate(const Target& target) {
        if (target.part == Target::Part::Close) {
            Destroy();
            return;
        }
        if (target.part != Target::Part::Row || target.row >= content.rows.size()) return;
        const Row row = content.rows[target.row];
        if (row.kind == RowKind::Toggle) Report(row.id, row.value ? 0 : 1);
        else if (row.kind == RowKind::Choice && target.option >= 0 && target.option != row.value) Report(row.id, target.option);
        else if (row.kind == RowKind::Button) Report(row.id, 1);
    }

    void MoveFocus(bool backwards) {
        interaction.focus = settings_panel::NextFocus(content, interaction.focus, backwards);
        Render();
    }

    // Arrow keys step a slider or a choice; Home and End jump to a slider's ends.
    void AdjustFocused(WPARAM key) {
        if (!interaction.focus || *interaction.focus >= content.rows.size()) return;
        const Row row = content.rows[*interaction.focus];
        const int step = StepFor(key);
        if (row.kind == RowKind::Slider) {
            int value = row.value + step;
            if (key == VK_HOME) value = row.minimum;
            if (key == VK_END) value = row.maximum;
            value = std::clamp(value, row.minimum, row.maximum);
            if (value != row.value) Report(row.id, value);
        } else if (row.kind == RowKind::Choice && step != 0 && !row.options.empty()) {
            const int last = static_cast<int>(row.options.size()) - 1;
            const int value = std::clamp(row.value + step, 0, last);
            if (value != row.value) Report(row.id, value);
        }
    }

    void KeyDown(WPARAM key) {
        if (key == VK_ESCAPE) {
            Destroy();
        } else if (key == VK_TAB) {
            MoveFocus(GetKeyState(VK_SHIFT) < 0);
        } else if (key == VK_RETURN || key == VK_SPACE) {
            if (interaction.focus) Activate(RowTarget(*interaction.focus));
        } else if (StepFor(key) != 0 || key == VK_HOME || key == VK_END) {
            AdjustFocused(key);
        }
    }

    void PrintClient(HDC target) const {
        if (lastFrame.pixels.empty()) return;
        BITMAPINFO bitmapInfo{};
        bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmapInfo.bmiHeader.biWidth = static_cast<LONG>(lastFrame.width);
        bitmapInfo.bmiHeader.biHeight = -static_cast<LONG>(lastFrame.height);
        bitmapInfo.bmiHeader.biPlanes = 1;
        bitmapInfo.bmiHeader.biBitCount = 32;
        SetDIBitsToDevice(target, 0, 0, lastFrame.width, lastFrame.height, 0, 0, 0, lastFrame.height,
            lastFrame.pixels.data(), &bitmapInfo, DIB_RGB_COLORS);
    }

    void OnDestroyed() {
        window = nullptr;
        canvas.reset();
        surface.Release();
        lastFrame = {};
        interaction = {};
        draggedRow.clear();
        trackingLeave = false;
    }

    LRESULT OnMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        switch (message) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            Render();
            return 0;
        }
        case WM_PRINTCLIENT: PrintClient(reinterpret_cast<HDC>(wparam)); return 0;
        case WM_LBUTTONDOWN: PointerDown(lparam); return 0;
        case WM_MOUSEMOVE: PointerMove(lparam); return 0;
        case WM_LBUTTONUP: PointerUp(lparam); return 0;
        case WM_MOUSELEAVE:
            trackingLeave = false;
            interaction.hovered = {};
            Render();
            return 0;
        case WM_CAPTURECHANGED:
            // Another window took the mouse: the press, or the drag, is over.
            // A normal release has already cleared both and changes nothing here.
            if (!interaction.pressed && draggedRow.empty()) return 0;
            interaction.pressed.reset();
            CancelSliderDrag();
            Render();
            return 0;
        case WM_KEYDOWN: KeyDown(wparam); return 0;
        case WM_DPICHANGED:
            Place(TopLeft());
            Render();
            return 0;
        case WM_CLOSE: Destroy(); return 0;
        case WM_NCDESTROY: OnDestroyed(); break;
        }
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        // Messages of a window that is already being replaced are not this panel's.
        if (!self || (self->window && self->window != hwnd)) return DefWindowProcW(hwnd, message, wparam, lparam);
        const LRESULT answer = self->OnMessage(hwnd, message, wparam, lparam);
        if (message == WM_NCDESTROY) SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return answer;
    }

    bool Create(HINSTANCE instance, HWND policyOwner, POINT anchor) {
        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.hInstance = instance;
        windowClass.lpfnWndProc = WindowProc;
        windowClass.lpszClassName = kClassName;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        const std::wstring caption = L"Sillune " + content.title;
        // Created at the anchor so it starts on, and takes the DPI of, that monitor.
        window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, kClassName, caption.c_str(), WS_POPUP,
            anchor.x, anchor.y, 1, 1, nullptr, nullptr, instance, this);
        if (!window) return false;
        // An editor of its widget: suppressed with it, never left over a fullscreen application.
        window_layer::Register(window, window_layer::Kind::Editor, policyOwner);
        return true;
    }
};

SettingsPanelWindow::SettingsPanelWindow() : impl_(std::make_unique<Impl>()) {}
SettingsPanelWindow::~SettingsPanelWindow() = default;

bool SettingsPanelWindow::Show(HINSTANCE instance, HWND policyOwner, POINT anchor, Content content, ChangeHandler changed) {
    Impl& panel = *impl_;
    panel.Destroy();
    panel.changed = std::move(changed);
    panel.accent = WindowsTheme().accent;
    panel.SetContent(std::move(content));
    if (!panel.Create(instance, policyOwner, anchor)) return false;
    panel.canvas = std::make_unique<WidgetCanvas>();
    const int gap = panel.Pixels(static_cast<float>(kAnchorGap));
    panel.Place({anchor.x + gap, anchor.y + gap});
    if (!panel.Render()) {
        panel.Destroy();
        return false;
    }
    ShowWindow(panel.window, SW_SHOWNORMAL);
    SetForegroundWindow(panel.window);
    return true;
}

void SettingsPanelWindow::Update(Content content) { impl_->Update(std::move(content)); }
void SettingsPanelWindow::Close() { impl_->Destroy(); }
bool SettingsPanelWindow::IsOpen() const noexcept { return impl_->window != nullptr; }
HWND SettingsPanelWindow::Handle() const noexcept { return impl_->window; }

}  // namespace sillune::platform::windows
