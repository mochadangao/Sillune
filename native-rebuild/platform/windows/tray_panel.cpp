#include "platform/windows/tray_panel.h"
#include "platform/windows/rounded_window_surface.h"
#include "platform/windows/widget_ui/layered_surface.h"
#include "platform/windows/widget_ui/text_fit.h"
#include "platform/windows/widget_ui/widget_canvas.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace sillune::platform::windows {
namespace {
constexpr const wchar_t* kClass = TrayPanelClass;
// Commands run in place (a toggle, a download) change the model while the
// panel is open; the timer re-reads it so the row follows a download's progress.
constexpr UINT_PTR kRefreshTimer = 1;
constexpr UINT kRefreshMilliseconds = 400;

// Layout in DIPs, taken from the approved 296px design.
constexpr float kWidth = 296, kPadding = 12, kGap = 10, kCornerRadius = 16;
constexpr float kHeaderHeight = 24, kMasterHeight = 64, kTileHeight = 56, kTileGap = 8;
constexpr float kButtonHeight = 40, kRowHeight = 38, kGroupPadding = 4, kFooterHeight = 34, kCustomHeight = 34;
constexpr float kIcon = 18, kLogo = 24, kUpdateButtonHeight = 31, kUpdatePadding = 9, kUpdateTitleLine = 18;
// A subtitle line's smallest height, so the update row keeps its shape even if
// measuring the wrapped text fails.
constexpr float kSmallSize = 11, kSmallLine = 15, kBodySize = 13, kButtonSize = 12.5f;
// The canvas is taller than the tallest panel, so measuring the update row
// never resizes the render target; only the measured height is composed.
constexpr float kCanvasHeight = 780;

constexpr std::uint32_t kPanel = 0x1a1b20, kAccent = 0x0a84ff, kWhite = 0xffffff;
constexpr std::uint32_t kGreen = 0x30d158, kGreenInk = 0x06210f, kReadyInk = 0x64b5ff;
constexpr std::uint32_t kExitTint = 0xff5c5c, kExitInk = 0xff8a80;
// An unavailable tile (the Dock Genie row without a running Dock) keeps its
// shape but drops back to this ink.
constexpr std::uint32_t kDimInk = 0x8a8d93;

enum class Glyph { Sparkle, Taskbar, Icons, Dock, Island, Organizer, Widgets, Pencil, Settings, Diagnostics, Exit, Next, Shuffle, Update, Install, Minimize, Genie };
struct Segment { float x0, y0, x1, y1; };

// The design's 24-unit stroke icons as line segments; round caps come from Stroke.
constexpr Segment kTaskbar[] = {{3, 4, 21, 4}, {21, 4, 21, 20}, {21, 20, 3, 20}, {3, 20, 3, 4}, {3, 15, 21, 15}};
constexpr Segment kDock[] = {{2, 15, 22, 15}, {22, 15, 22, 20}, {22, 20, 2, 20}, {2, 20, 2, 15}};
constexpr Segment kIsland[] = {{7, 8, 17, 8}, {7, 16, 17, 16}, {13, 12, 17, 12}};
constexpr Segment kSettings[] = {{4, 7, 13, 7}, {17, 7, 20, 7}, {4, 17, 7, 17}, {11, 17, 20, 17}};
constexpr Segment kDiagnostics[] = {{3, 12, 7, 12}, {7, 12, 9.5f, 6}, {9.5f, 6, 13.5f, 18}, {13.5f, 18, 16, 12}, {16, 12, 21, 12}};
constexpr Segment kExit[] = {{10, 4, 5, 4}, {5, 4, 5, 20}, {5, 20, 10, 20}, {15, 8, 19, 12}, {19, 12, 15, 16}, {9, 12, 19, 12}};
constexpr Segment kNext[] = {{5, 12, 19, 12}, {13, 6, 19, 12}, {19, 12, 13, 18}};
constexpr Segment kShuffle[] = {{3, 7, 7, 7}, {7, 7, 17, 17}, {17, 17, 21, 17}, {3, 17, 7, 17}, {7, 17, 10, 14},
    {14, 10, 17, 7}, {17, 7, 21, 7}, {18, 4, 21, 7}, {21, 7, 18, 10}, {18, 14, 21, 17}, {21, 17, 18, 20}};
constexpr Segment kUpdate[] = {{12, 4, 12, 14}, {7.5f, 10, 12, 14.5f}, {12, 14.5f, 16.5f, 10}, {5, 19, 19, 19}};
constexpr Segment kInstall[] = {{5, 4, 5, 20}, {9, 12, 20, 12}, {15.5f, 7.5f, 20, 12}, {20, 12, 15.5f, 16.5f}};
constexpr Segment kOrganizer[] = {{3, 5, 21, 5}, {21, 5, 21, 19}, {21, 19, 3, 19}, {3, 19, 3, 5},
    {12, 9, 12, 15}, {9.5f, 12.5f, 12, 15}, {12, 15, 14.5f, 12.5f}};
// A window with a down arrow: the standalone macOS minimize animation.
constexpr Segment kMinimize[] = {{4, 3, 20, 3}, {20, 3, 20, 11}, {20, 11, 4, 11}, {4, 11, 4, 3},
    {12, 13, 12, 20}, {9, 17, 12, 20}, {12, 20, 15, 17}};
// A window funnelling into the Dock baseline: its Genie animation.
constexpr Segment kGenie[] = {{3, 4, 21, 4}, {21, 4, 14, 16}, {14, 16, 10, 16}, {10, 16, 3, 4},
    {12, 16, 12, 20}, {2, 20, 22, 20}};
constexpr Segment kPencil[] = {{4, 20, 8, 20}, {8, 20, 19, 9}, {19, 9, 15, 5}, {15, 5, 4, 16},
    {4, 16, 4, 20}, {13.5f, 6.5f, 17.5f, 10.5f}};

// A round-capped stroke. The canvas line has square ends, while the design's
// icons use round caps and joins, so each end gets a dot of the stroke's width.
void Stroke(WidgetCanvas& canvas, float x0, float y0, float x1, float y1, float thickness, std::uint32_t rgb) {
    canvas.Line(x0, y0, x1, y1, rgb, 1, thickness);
    canvas.Ellipse({x0 - thickness / 2, y0 - thickness / 2, thickness, thickness}, rgb);
    canvas.Ellipse({x1 - thickness / 2, y1 - thickness / 2, thickness, thickness}, rgb);
}

void DrawGlyph(WidgetCanvas& canvas, Glyph glyph, float x, float y, std::uint32_t rgb) {
    const float unit = kIcon / 24, thickness = 1.8f * unit;
    const auto stroke = [&](float x0, float y0, float x1, float y1) {
        Stroke(canvas, x + x0 * unit, y + y0 * unit, x + x1 * unit, y + y1 * unit, thickness, rgb);
    };
    const auto strokes = [&](const Segment* segments, std::size_t count) {
        for (std::size_t index = 0; index < count; ++index)
            stroke(segments[index].x0, segments[index].y0, segments[index].x1, segments[index].y1);
    };
    const auto box = [&](float left, float top, float width, float height, float radius) {
        canvas.Rounded({x + left * unit, y + top * unit, width * unit, height * unit}, radius * unit, rgb);
    };
    const auto ring = [&](float centerX, float centerY, float radius) {
        canvas.AnnularSector(x + centerX * unit, y + centerY * unit, (radius - .9f) * unit, (radius + .9f) * unit,
                             0, 360, rgb);
    };
    const auto star = [&](float centerX, float centerY, float outer, float inner) {
        std::vector<float> points;
        for (int tip = 0; tip < 8; ++tip) {
            const float angle = tip * 3.14159265358979323846f / 4, radius = tip % 2 ? inner : outer;
            points.push_back(x + (centerX + std::sin(angle) * radius) * unit);
            points.push_back(y + (centerY - std::cos(angle) * radius) * unit);
        }
        canvas.Polygon(points, rgb);
    };
    switch (glyph) {
    case Glyph::Sparkle: star(12, 10, 7, 2.5f); star(19, 19, 3, 1.1f); break;
    case Glyph::Taskbar: strokes(kTaskbar, std::size(kTaskbar)); break;
    case Glyph::Icons:
        box(4, 4, 6, 6, 1.5f); box(14, 4, 6, 6, 1.5f); box(4, 14, 6, 6, 1.5f); box(14, 14, 6, 6, 1.5f);
        break;
    case Glyph::Dock:
        strokes(kDock, std::size(kDock));
        box(5, 9, 4, 6, 1); box(10, 6, 4, 9, 1); box(15, 10, 4, 5, 1);
        break;
    case Glyph::Island:
        strokes(kIsland, std::size(kIsland));
        canvas.AnnularSector(x + 7 * unit, y + 12 * unit, 3.1f * unit, 4.9f * unit, 270, 180, rgb);
        canvas.AnnularSector(x + 17 * unit, y + 12 * unit, 3.1f * unit, 4.9f * unit, 90, 180, rgb);
        box(6.8f, 10.8f, 2.4f, 2.4f, 1.2f);
        break;
    case Glyph::Widgets:
        box(3, 4, 8, 8, 2); box(13.5f, 4, 7.5f, 4, 1.6f);
        box(13.5f, 10.5f, 7.5f, 9.5f, 2); box(3, 14.5f, 8, 5.5f, 1.6f);
        break;
    case Glyph::Organizer: strokes(kOrganizer, std::size(kOrganizer)); break;
    case Glyph::Minimize: strokes(kMinimize, std::size(kMinimize)); break;
    case Glyph::Genie: strokes(kGenie, std::size(kGenie)); break;
    case Glyph::Pencil: strokes(kPencil, std::size(kPencil)); break;
    case Glyph::Settings: strokes(kSettings, std::size(kSettings)); ring(15, 7, 2); ring(9, 17, 2); break;
    case Glyph::Diagnostics: strokes(kDiagnostics, std::size(kDiagnostics)); break;
    case Glyph::Exit: strokes(kExit, std::size(kExit)); break;
    case Glyph::Next: strokes(kNext, std::size(kNext)); break;
    case Glyph::Shuffle: strokes(kShuffle, std::size(kShuffle)); break;
    case Glyph::Update: strokes(kUpdate, std::size(kUpdate)); break;
    case Glyph::Install: strokes(kInstall, std::size(kInstall)); break;
    }
}

// The footer shows the launch context, which cannot change while the panel is open.
bool Elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD bytes = 0;
    const bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &bytes) != FALSE &&
        elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return elevated;
}

bool Same(const TrayPanelState& left, const TrayPanelState& right) {
    return left.version == right.version &&
        left.beautification == right.beautification && left.taskbar == right.taskbar && left.icons == right.icons &&
        left.dock == right.dock && left.island == right.island && left.organizer == right.organizer &&
        left.minimizeAnimation == right.minimizeAnimation && left.dockAnimation == right.dockAnimation &&
        left.visibleItems == right.visibleItems && left.update == right.update &&
        left.updateVersion == right.updateVersion && left.updateProgress == right.updateProgress;
}

struct Hit { WidgetRect rect; float radius = 0; TrayAction action = TrayAction::Open; };
// Where the sections start, in DIPs from the panel's top edge.
struct Sections {
    float header = 0, update = 0, updateHeight = 0, master = 0, grid = 0;
    float pair = 0, group = 0, custom = 0, footer = 0, height = 0;
};
// Where the update row's text and button sit; the text width decides how many
// lines the subtitle wraps to.
struct UpdateLayout { float textLeft = 0, textWidth = 0, buttonWidth = 0; };

struct Panel {
    HWND window = nullptr;
    std::function<TrayPanelState()> read;
    std::function<void(TrayAction)> apply;
    std::unique_ptr<WidgetCanvas> canvas;
    LayeredSurface surface;
    TrayPanelState model;
    std::vector<Hit> hits;
    UpdateLayout updateLayout;
    POINT anchor{};
    unsigned dpi = 96;
    int focus = -1, pressed = -1;
    bool done = false, elevated = false;
    std::optional<TrayAction> closing;

    int Pixel(float value) const { return MulDiv(static_cast<int>(std::lround(value)), static_cast<int>(dpi), 96); }
    POINT Dip(LPARAM lparam) const {
        return {MulDiv(GET_X_LPARAM(lparam), 96, static_cast<int>(dpi)),
                MulDiv(GET_Y_LPARAM(lparam), 96, static_cast<int>(dpi))};
    }
    int HitAt(POINT point) const {
        for (std::size_t index = 0; index < hits.size(); ++index) {
            const auto& rect = hits[index].rect;
            if (point.x >= rect.x && point.y >= rect.y && point.x < rect.x + rect.width && point.y < rect.y + rect.height)
                return static_cast<int>(index);
        }
        return -1;
    }
    void Text(const std::wstring& text, WidgetRect rect, float size, std::uint32_t rgb = kWhite, float alpha = 1,
              bool semibold = false, WidgetTextAlign align = WidgetTextAlign::Left) const {
        canvas->Text(text, rect, size, rgb, alpha, semibold, align);
    }
    bool HasUpdate() const { return model.update != TrayPanelUpdate::None; }
    bool HasUpdateButton() const {
        return model.update == TrayPanelUpdate::Available || model.update == TrayPanelUpdate::Ready;
    }
    const wchar_t* UpdateButtonText() const {
        return model.update == TrayPanelUpdate::Available ? L"下载并安装" : L"立即安装";
    }
    std::wstring UpdateTitle() const {
        switch (model.update) {
        case TrayPanelUpdate::Available: return L"发现新版本 v" + model.updateVersion;
        case TrayPanelUpdate::Downloading: return L"正在下载更新…";
        case TrayPanelUpdate::Ready: return L"v" + model.updateVersion + L" 已下载完成";
        case TrayPanelUpdate::Installing: return L"正在启动安装程序…";
        case TrayPanelUpdate::None: break;
        }
        return {};
    }
    std::wstring UpdateSubtitle() const {
        switch (model.update) {
        case TrayPanelUpdate::Available: return L"可直接在 Sillune 中下载并安装";
        case TrayPanelUpdate::Downloading:
            return L"v" + model.updateVersion + L" · 已完成 " + std::to_wstring(std::clamp(model.updateProgress, 0, 100)) + L"%";
        case TrayPanelUpdate::Ready: return L"安装会关闭并重新启动 Sillune";
        case TrayPanelUpdate::Installing: return L"v" + model.updateVersion + L" · 安装会重新启动 Sillune";
        case TrayPanelUpdate::None: break;
        }
        return {};
    }

    bool Visible(ui::TrayMenuItem item) const {
        return (model.visibleItems & ui::TrayMenuItemBit(item)) != 0;
    }
    int VisibleTiles() const {
        int count = 0;
        count += Visible(ui::TrayMenuItem::Taskbar) ? 1 : 0;
        count += Visible(ui::TrayMenuItem::Icons) ? 1 : 0;
        count += Visible(ui::TrayMenuItem::Dock) ? 1 : 0;
        count += Visible(ui::TrayMenuItem::Island) ? 1 : 0;
        count += Visible(ui::TrayMenuItem::Organizer) ? 1 : 0;
        count += Visible(ui::TrayMenuItem::MinimizeAnimation) ? 1 : 0;
        count += Visible(ui::TrayMenuItem::DockGenieAnimation) ? 1 : 0;
        count += Visible(ui::TrayMenuItem::Widgets) ? 1 : 0;
        return count;
    }
    int VisibleWallpaperButtons() const {
        return (Visible(ui::TrayMenuItem::NextWallpaper) ? 1 : 0) +
            (Visible(ui::TrayMenuItem::RandomWallpaper) ? 1 : 0);
    }
    int VisibleRows() const {
        return (Visible(ui::TrayMenuItem::Open) ? 1 : 0) +
            (Visible(ui::TrayMenuItem::OpenDiagnostics) ? 1 : 0);
    }

    // Requires an open canvas: both the button and the wrapped subtitle are measured.
    Sections Measure() {
        Sections sections;
        sections.header = kPadding;
        sections.update = sections.header + kHeaderHeight + kGap;
        float top = sections.update;
        if (HasUpdate()) {
            updateLayout = {};
            updateLayout.textLeft = kPadding + 12 + kIcon + 10;
            updateLayout.buttonWidth = HasUpdateButton() ? canvas->MeasureText(UpdateButtonText(), kButtonSize, true) + 24 : 0;
            updateLayout.textWidth = kWidth - kPadding - 10 -
                (updateLayout.buttonWidth > 0 ? updateLayout.buttonWidth + 10 : 0) - updateLayout.textLeft;
            const auto subtitle = canvas->MeasureWrappedText(UpdateSubtitle(), updateLayout.textWidth, kSmallSize);
            sections.updateHeight = 2 * kUpdatePadding + kUpdateTitleLine + std::max(subtitle, kSmallLine);
            top += sections.updateHeight + kGap;
        }
        sections.master = top;
        if (Visible(ui::TrayMenuItem::Beautification)) top += kMasterHeight + kGap;
        sections.grid = top;
        const int tiles = VisibleTiles();
        if (tiles > 0) {
            const int rows = (tiles + 1) / 2;
            top += rows * kTileHeight + (rows - 1) * kTileGap + kGap;
        }
        sections.pair = top;
        if (VisibleWallpaperButtons() > 0) top += kButtonHeight + kGap;
        sections.group = top;
        const int rows = VisibleRows();
        if (rows > 0) top += 2 * kGroupPadding + rows * kRowHeight + kGap;
        sections.custom = top;
        top += kCustomHeight + kGap;
        sections.footer = top;
        sections.height = top + kFooterHeight + kPadding;
        return sections;
    }

    void Header(float top) {
        canvas->Rounded({kPadding, top, kLogo, kLogo}, 7, kAccent);
        Text(L"S", {kPadding, top, kLogo, kLogo}, kBodySize, kWhite, 1, true, WidgetTextAlign::Center);
        Text(L"Sillune", {kPadding + kLogo + 8, top, 120, kLogo}, 14.5f, kWhite, .94f, true);
        const std::wstring chip = L"v" + model.version;
        const float chipWidth = canvas->MeasureText(chip, 11.5f) + 18;
        canvas->Rounded({kWidth - kPadding - chipWidth, top + 1, chipWidth, 22}, 11, kWhite, .08f);
        Text(chip, {kWidth - kPadding - chipWidth, top + 1, chipWidth, 22}, 11.5f, kWhite, .72f, false,
             WidgetTextAlign::Center);
    }

    void UpdateRow(float top, float height) {
        const bool available = model.update == TrayPanelUpdate::Available;
        const std::uint32_t tint = available ? kGreen : kAccent;
        const WidgetRect row{kPadding, top, kWidth - 2 * kPadding, height};
        const WidgetRect inside{row.x + 1, row.y + 1, row.width - 2, row.height - 2};
        // The canvas has no solid rounded outline: paint the border colour, put
        // the panel back inside it, then the row's own translucent fill.
        canvas->Rounded(row, 14, tint, .34f);
        canvas->Rounded(inside, 13, kPanel, .92f);
        canvas->Rounded(inside, 13, tint, available ? .14f : .2f);
        DrawGlyph(*canvas, available || model.update == TrayPanelUpdate::Downloading ? Glyph::Update : Glyph::Install,
                  row.x + 12, top + (height - kIcon) / 2, available ? kGreen : kReadyInk);
        const float textTop = top + kUpdatePadding;
        Text(FitWeightedText(*canvas, UpdateTitle(), updateLayout.textWidth, kBodySize, WidgetTextWeight::Semibold),
             {updateLayout.textLeft, textTop, updateLayout.textWidth, kUpdateTitleLine}, kBodySize, kWhite, .94f, true);
        canvas->WrappedText(UpdateSubtitle(), {updateLayout.textLeft, textTop + kUpdateTitleLine, updateLayout.textWidth,
             height - 2 * kUpdatePadding - kUpdateTitleLine}, kSmallSize, kWhite, .62f);
        if (!HasUpdateButton()) return;
        const float left = row.x + row.width - 10 - updateLayout.buttonWidth;
        const float buttonTop = top + (height - kUpdateButtonHeight) / 2;
        canvas->Rounded({left, buttonTop, updateLayout.buttonWidth, kUpdateButtonHeight}, 9, tint);
        Text(UpdateButtonText(), {left, buttonTop, updateLayout.buttonWidth, kUpdateButtonHeight}, kButtonSize,
             available ? kGreenInk : kWhite, 1, true, WidgetTextAlign::Center);
        hits.push_back({{left, buttonTop, updateLayout.buttonWidth, kUpdateButtonHeight}, 9, TrayAction::Update});
    }

    void Master(float top) {
        const float width = kWidth - 2 * kPadding;
        canvas->Rounded({kPadding, top, width, kMasterHeight}, 16, model.beautification ? kAccent : kWhite,
                        model.beautification ? 1.f : .08f);
        canvas->Ellipse({kPadding + 14, top + 15, 34, 34}, kWhite, .2f);
        DrawGlyph(*canvas, Glyph::Sparkle, kPadding + 22, top + 23, kWhite);
        Text(L"桌面美化", {kPadding + 60, top + 12, 150, 22}, 15, kWhite, .94f, true);
        Text(model.beautification ? L"一键开关四项美化模块" : L"已暂停四项美化模块", {kPadding + 60, top + 35, 150, 17},
             11.5f, kWhite, .82f);
        const float switchLeft = kPadding + width - 14 - 40, switchTop = top + (kMasterHeight - 22) / 2;
        canvas->Rounded({switchLeft, switchTop, 40, 22}, 11, kWhite, model.beautification ? 1.f : .35f);
        canvas->Ellipse({switchLeft + (model.beautification ? 21.f : 3.f), switchTop + 3, 16, 16},
                        model.beautification ? kAccent : kWhite);
        hits.push_back({{kPadding, top, width, kMasterHeight}, 16, TrayAction::ToggleBeautification});
    }

    void Items(float top) {
        struct Tile {
            const wchar_t* title;
            Glyph glyph;
            bool on, entry, module;
            TrayAction action;
            // The Dock Genie row stays visible but unavailable until Dock runs.
            bool needsDock;
        };
        std::vector<Tile> tiles;
        if (Visible(ui::TrayMenuItem::Taskbar))
            tiles.push_back({L"任务栏美化", Glyph::Taskbar, model.beautification && model.taskbar, false, true, TrayAction::ToggleTaskbar, false});
        if (Visible(ui::TrayMenuItem::Icons))
            tiles.push_back({L"图标隐藏", Glyph::Icons, model.beautification && model.icons, false, true, TrayAction::ToggleIcons, false});
        if (Visible(ui::TrayMenuItem::Dock))
            tiles.push_back({L"Dock 栏", Glyph::Dock, model.beautification && model.dock, false, true, TrayAction::ToggleDock, false});
        if (Visible(ui::TrayMenuItem::Island))
            tiles.push_back({L"灵动岛", Glyph::Island, model.beautification && model.island, false, true, TrayAction::ToggleIsland, false});
        if (Visible(ui::TrayMenuItem::Organizer))
            tiles.push_back({L"图标收纳", Glyph::Organizer, model.organizer, false, false, TrayAction::ToggleOrganizer, false});
        if (Visible(ui::TrayMenuItem::MinimizeAnimation))
            tiles.push_back({L"最小化动画", Glyph::Minimize, model.minimizeAnimation, false, false, TrayAction::ToggleMinimizeAnimation, false});
        if (Visible(ui::TrayMenuItem::DockGenieAnimation))
            tiles.push_back({L"Dock 神灯", Glyph::Genie, model.dockAnimation, false, false, TrayAction::ToggleDockAnimation, true});
        if (Visible(ui::TrayMenuItem::Widgets))
            tiles.push_back({L"桌面组件", Glyph::Widgets, false, true, false, TrayAction::OpenWidgets, false});
        const float half = (kWidth - 2 * kPadding - kTileGap) / 2;
        for (std::size_t index = 0; index < tiles.size(); ++index) {
            const auto& tile = tiles[index];
            const bool fullRow = index + 1 == tiles.size() && tiles.size() % 2 == 1;
            const float width = fullRow ? kWidth - 2 * kPadding : half;
            const float left = kPadding + static_cast<float>(index % 2) * (half + kTileGap);
            const float y = top + static_cast<float>(index / 2) * (kTileHeight + kTileGap);
            // Paused beauty modules only move again through the master switch;
            // the organizer and both animation switches stay independent. The
            // Dock Genie row needs a running Dock before it can be selected.
            const bool available = (!tile.needsDock || model.dock) &&
                (tile.entry || !tile.module || model.beautification);
            const auto ink = available ? kWhite : kDimInk;
            canvas->Rounded({left, y, width, kTileHeight}, 16, tile.on ? kAccent : kWhite,
                            tile.on ? .92f : available ? .075f : .035f);
            canvas->Ellipse({left + 10, y + 13, 30, 30}, kWhite, tile.on ? .22f : .12f);
            DrawGlyph(*canvas, tile.glyph, left + 16, y + 19, ink);
            Text(tile.title, {left + 50, y + 9, width - 60, 20}, kBodySize, ink, available ? .94f : .55f, true);
            if (tile.entry) {
                Text(L"组件列表", {left + 50, y + 30, width - 72, 16}, kSmallSize, ink, .6f);
                canvas->Line(left + width - 18, y + 22, left + width - 13, y + 28, kWhite, .5f, 1.8f);
                canvas->Line(left + width - 13, y + 28, left + width - 18, y + 34, kWhite, .5f, 1.8f);
            } else {
                const auto subtitle = tile.needsDock && !model.dock ? L"需开启 Dock"
                    : tile.module && !model.beautification ? L"已暂停"
                    : tile.on ? L"已开启" : L"已关闭";
                Text(subtitle, {left + 50, y + 30, width - 60, 16}, kSmallSize, ink,
                     available ? (tile.on ? .88f : .6f) : .4f);
            }
            if (available) hits.push_back({{left, y, width, kTileHeight}, 16, tile.action});
        }
    }

    void WallpaperButtons(float top) {
        struct Button { const wchar_t* title; Glyph glyph; TrayAction action; };
        std::vector<Button> buttons;
        if (Visible(ui::TrayMenuItem::NextWallpaper))
            buttons.push_back({L"下一张壁纸", Glyph::Next, TrayAction::NextWallpaper});
        if (Visible(ui::TrayMenuItem::RandomWallpaper))
            buttons.push_back({L"随机壁纸", Glyph::Shuffle, TrayAction::RandomWallpaper});
        const float half = (kWidth - 2 * kPadding - kTileGap) / 2;
        for (std::size_t index = 0; index < buttons.size(); ++index) {
            const bool fullRow = buttons.size() == 1;
            const float width = fullRow ? kWidth - 2 * kPadding : half;
            const float left = kPadding + static_cast<float>(index) * (half + kTileGap);
            canvas->Rounded({left, top, width, kButtonHeight}, 14, kWhite, .075f);
            const float textWidth = canvas->MeasureText(buttons[index].title, kButtonSize);
            const float start = left + (width - kIcon - 8 - textWidth) / 2;
            DrawGlyph(*canvas, buttons[index].glyph, start, top + (kButtonHeight - kIcon) / 2, kWhite);
            Text(buttons[index].title, {start + kIcon + 8, top, textWidth, kButtonHeight}, kButtonSize, kWhite, .94f);
            hits.push_back({{left, top, width, kButtonHeight}, 14, buttons[index].action});
        }
    }

    void Rows(float top) {
        struct Row { const wchar_t* title; Glyph glyph; TrayAction action; };
        std::vector<Row> rows;
        if (Visible(ui::TrayMenuItem::Open))
            rows.push_back({L"打开设置", Glyph::Settings, TrayAction::Open});
        if (Visible(ui::TrayMenuItem::OpenDiagnostics))
            rows.push_back({L"诊断与维护", Glyph::Diagnostics, TrayAction::OpenDiagnostics});
        if (rows.empty()) return;
        const auto count = static_cast<float>(rows.size());
        const float width = kWidth - 2 * kPadding;
        canvas->Rounded({kPadding, top, width, 2 * kGroupPadding + count * kRowHeight}, 14, kWhite, .06f);
        for (std::size_t index = 0; index < rows.size(); ++index) {
            const float y = top + kGroupPadding + static_cast<float>(index) * kRowHeight;
            DrawGlyph(*canvas, rows[index].glyph, kPadding + 14, y + (kRowHeight - kIcon) / 2, kWhite);
            Text(rows[index].title, {kPadding + 42, y, width - 56, kRowHeight}, kBodySize, kWhite, .92f);
            hits.push_back({{kPadding + 4, y, width - 8, kRowHeight}, 7, rows[index].action});
        }
    }

    // The settings shortcut stays at the bottom of the panel. It is never
    // hidden, so the panel always has a way back to its own configuration.
    void CustomMenu(float top) {
        const float width = kWidth - 2 * kPadding;
        canvas->Rounded({kPadding, top, width, kCustomHeight}, 12, kWhite, .045f);
        DrawGlyph(*canvas, Glyph::Pencil, kPadding + 10, top + (kCustomHeight - kIcon) / 2, kWhite);
        Text(L"自定义托盘菜单…", {kPadding + 38, top, width - 60, kCustomHeight}, kBodySize, kWhite, .78f);
        canvas->Line(kPadding + width - 18, top + 13, kPadding + width - 13, top + 17, kWhite, .42f, 1.8f);
        canvas->Line(kPadding + width - 13, top + 17, kPadding + width - 18, top + 21, kWhite, .42f, 1.8f);
        hits.push_back({{kPadding, top, width, kCustomHeight}, 12, TrayAction::OpenTraySettings});
    }

    void Footer(float top) {
        std::wstring status = elevated ? L"管理员模式" : L"";
        Text(status, {kPadding + 4, top, 180, kFooterHeight - 4}, 12, kWhite, .62f);
        const float width = canvas->MeasureText(L"退出", 12, true) + kIcon + 6 + 24;
        const float left = kWidth - kPadding - 4 - width, y = top + 2;
        canvas->Rounded({left, y, width, 30}, 10, kExitTint, .14f);
        DrawGlyph(*canvas, Glyph::Exit, left + 12, y + 6, kExitInk);
        Text(L"退出", {left + 12 + kIcon + 6, y, width - kIcon - 30, 30}, 12, kExitInk, 1, true);
        hits.push_back({{left, y, width, 30}, 10, TrayAction::Exit});
    }

    // Hangs off the tray icon that was clicked: the panel's right edge stays
    // under the click and a bottom taskbar gets it directly above the work
    // area, so it tracks the icon instead of snapping to the screen corner.
    // The bottom stays put when the update row appears while it is open.
    POINT Origin(float height) const {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (!GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return anchor;
        const LONG width = Pixel(kWidth), panelHeight = Pixel(height);
        LONG left = anchor.x - width;
        LONG top = anchor.y - panelHeight;
        // A bottom or top taskbar lies outside the work area; rest the panel on
        // that edge. A side or auto-hidden taskbar keeps the click as the edge.
        if (anchor.y >= monitor.rcWork.bottom) top = monitor.rcWork.bottom - panelHeight;
        else if (anchor.y <= monitor.rcWork.top) top = monitor.rcWork.top;
        left = std::clamp(left, monitor.rcWork.left, std::max(monitor.rcWork.left, monitor.rcWork.right - width));
        top = std::clamp(top, monitor.rcWork.top, std::max(monitor.rcWork.top, monitor.rcWork.bottom - panelHeight));
        return {left, top};
    }

    bool Render() {
        if (!canvas->Begin(kWidth, kCanvasHeight, dpi)) return false;
        hits.clear();
        const Sections sections = Measure();
        // Border and background: the 1px light edge is the design's outline.
        canvas->Rounded({0, 0, kWidth, sections.height}, kCornerRadius, kWhite, .1f);
        canvas->Rounded({1, 1, kWidth - 2, sections.height - 2}, kCornerRadius - 1, kPanel, .92f);
        Header(sections.header);
        if (HasUpdate()) UpdateRow(sections.update, sections.updateHeight);
        if (Visible(ui::TrayMenuItem::Beautification)) Master(sections.master);
        Items(sections.grid);
        WallpaperButtons(sections.pair);
        Rows(sections.group);
        CustomMenu(sections.custom);
        Footer(sections.footer);
        if (focus >= 0 && focus < static_cast<int>(hits.size())) {
            const auto& hit = hits[static_cast<std::size_t>(focus)];
            canvas->Rounded(hit.rect, hit.radius, kWhite, .1f);
        }
        WidgetBitmap bitmap;
        if (!canvas->Finish(bitmap) || !surface.Upload(bitmap)) return false;
        return surface.Compose(window, Origin(sections.height), {Pixel(kWidth), Pixel(sections.height)});
    }

    void Refresh() {
        auto next = read ? read() : TrayPanelState{};
        if (Same(model, next)) return;
        model = std::move(next);
        Render();
    }

    void Activate(TrayAction action) {
        switch (action) {
        case TrayAction::Open:
        case TrayAction::OpenDiagnostics:
        case TrayAction::OpenWidgets:
        case TrayAction::OpenTraySettings:
        case TrayAction::Exit:
            closing = action;
            done = true;
            return;
        default: break;
        }
        if (apply) apply(action);
        Refresh();
    }

    LRESULT KeyDown(WPARAM key) {
        if (key == VK_ESCAPE) { done = true; return 0; }
        if (key == VK_UP || key == VK_DOWN || key == VK_HOME || key == VK_END || key == VK_TAB) {
            const int count = static_cast<int>(hits.size());
            if (!count) return 0;
            const bool backward = key == VK_UP || key == VK_END || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
            focus = focus < 0 ? (backward ? count - 1 : 0) : (focus + (backward ? -1 : 1) + count) % count;
            Render();
            return 0;
        }
        if ((key == VK_RETURN || key == VK_SPACE) && focus >= 0 && focus < static_cast<int>(hits.size()))
            Activate(hits[static_cast<std::size_t>(focus)].action);
        return 0;
    }

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* panel = reinterpret_cast<Panel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            panel = static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            panel->window = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(panel));
        }
        if (!panel) return DefWindowProcW(hwnd, message, wparam, lparam);
        switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            EndPaint(hwnd, &paint);
            panel->Render();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd;
            TrackMouseEvent(&track);
            const int hover = panel->HitAt(panel->Dip(lparam));
            if (hover != panel->focus) { panel->focus = hover; panel->Render(); }
            return 0;
        }
        case WM_MOUSELEAVE:
            panel->focus = -1;
            panel->Render();
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN: {
            RECT client{};
            GetClientRect(hwnd, &client);
            if (!PtInRect(&client, {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)})) { panel->done = true; return 0; }
            if (message == WM_LBUTTONDOWN) panel->pressed = panel->HitAt(panel->Dip(lparam));
            return 0;
        }
        case WM_LBUTTONUP: {
            const int hit = panel->HitAt(panel->Dip(lparam));
            const int wasPressed = panel->pressed;
            panel->pressed = -1;
            if (hit >= 0 && hit == wasPressed) panel->Activate(panel->hits[static_cast<std::size_t>(hit)].action);
            return 0;
        }
        case WM_KEYDOWN: return panel->KeyDown(wparam);
        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lparam) != hwnd) panel->done = true;
            return 0;
        case WM_ACTIVATEAPP:
            if (!wparam) panel->done = true;
            return 0;
        case WM_CANCELMODE:
        case WM_CLOSE:
        case WM_DESTROY:
            panel->done = true;
            return 0;
        case WM_TIMER:
            if (wparam == kRefreshTimer) panel->Refresh();
            return 0;
        default: return DefWindowProcW(hwnd, message, wparam, lparam);
        }
    }
};
}

std::optional<TrayAction> ShowTrayPanel(HWND owner, POINT position, std::function<TrayPanelState()> read,
                                        std::function<void(TrayAction)> apply) {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpfnWndProc = Panel::WindowProc;
    windowClass.lpszClassName = kClass;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return {};
    Panel panel;
    panel.read = std::move(read);
    panel.apply = std::move(apply);
    panel.anchor = position;
    panel.model = panel.read ? panel.read() : TrayPanelState{};
    panel.elevated = Elevated();
    panel.canvas = std::make_unique<WidgetCanvas>();
    // Created over the click's monitor so the window reports that monitor's DPI.
    panel.window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED, kClass, L"", WS_POPUP,
                                   position.x, position.y, 1, 1, owner, nullptr, windowClass.hInstance, &panel);
    if (!panel.window) return {};
    if (const auto windowDpi = GetDpiForWindow(panel.window)) panel.dpi = windowDpi;
    // An explicit user action: never suppressed by fullscreen or desktop policy.
    window_layer::Register(panel.window, window_layer::Kind::ExplicitTool, owner);
    ConfigureRoundedWindow(panel.window, kCornerRadius * panel.dpi / 96.f, true);
    if (!panel.Render()) { DestroyWindow(panel.window); return {}; }
    ShowWindow(panel.window, SW_SHOW);
    SetForegroundWindow(panel.window);
    SetCapture(panel.window);
    SetTimer(panel.window, kRefreshTimer, kRefreshMilliseconds, nullptr);
    MSG message{};
    bool quit = false;
    while (!panel.done && IsWindow(owner) && IsWindow(panel.window)) {
        const int got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) { quit = got == 0; break; }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (GetCapture() == panel.window) ReleaseCapture();
    DestroyWindow(panel.window);
    if (quit) PostQuitMessage(static_cast<int>(message.wParam));
    return panel.closing;
}
}
