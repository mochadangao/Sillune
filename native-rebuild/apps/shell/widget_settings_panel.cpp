#include "apps/shell/widget_settings_panel.h"
#include "apps/shell/organizer_settings_panel.h"
#include "vendor/nlohmann/json.hpp"
#include <windows.h>
#include <algorithm>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

namespace sillune::shell {
namespace {
using Json = nlohmann::json;
using settings_panel::Content;
using settings_panel::Row;
using settings_panel::RowKind;
using PageCommand = ui::PageCommand;

constexpr char kMaterialRow[] = "material";
constexpr char kStyleRow[] = "style";
constexpr char kScaleRow[] = "scale";
constexpr char kResetRow[] = "reset";
constexpr char kSizeRow[] = "size";
constexpr char kShapeRow[] = "shape";
constexpr char kPositionRow[] = "position";
constexpr char kFocusRow[] = "focus";
constexpr char kShortBreakRow[] = "shortBreak";
constexpr char kLongBreakRow[] = "longBreak";
constexpr char kRoundsRow[] = "rounds";
constexpr char kAutoStartRow[] = "autoStart";
constexpr char kSoundRow[] = "sound";
constexpr char kYearlyRow[] = "yearly";
constexpr char kCountUpRow[] = "countUp";
constexpr char kIntervalRow[] = "interval";
constexpr char kShuffleRow[] = "shuffle";
constexpr char kIconScaleRow[] = "iconScale";
constexpr char kIconSpacingRow[] = "iconSpacing";
constexpr char kAutoHideRow[] = "autoHide";
constexpr char kAutoPopupRow[] = "autoPopup";

// The ranges the settings page's sliders send (core/ui/page_bridge.cpp).
constexpr int kClockScaleMinimum = 50;
constexpr int kClockScaleMaximum = 300;
constexpr int kDockIconScaleMinimum = 50;
constexpr int kDockIconScaleMaximum = 120;
constexpr int kDockIconSpacingMinimum = 4;
constexpr int kDockIconSpacingMaximum = 24;
constexpr int kPomodoroFocusMinimum = 1;
constexpr int kPomodoroFocusMaximum = 120;
constexpr int kPomodoroBreakMinimum = 1;
constexpr int kPomodoroBreakMaximum = 60;
constexpr int kPomodoroRoundsMinimum = 2;
constexpr int kPomodoroRoundsMaximum = 8;
constexpr int kMomentsIntervalMinimum = 3;
constexpr int kMomentsIntervalMaximum = 600;
// The weather panel looks places up in the bundled table; five results fit the
// panel beside its other rows without scrolling.
constexpr std::size_t kPlaceResultLimit = 5;
constexpr char kPlaceAutoRow[] = "autoPlace";
constexpr char kPlacePrefix[] = "place:";

std::wstring Text(bool english, const wchar_t* chinese, const wchar_t* translated) {
    return english ? translated : chinese;
}

std::wstring Wide(const char* text) {
    return std::wstring(text, text + std::string_view(text).size());
}

// UTF-8 text a state message carries (city names) to what the panel draws.
std::wstring WideUtf8(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
        wide.data(), size);
    return wide;
}

Row ChoiceRow(const char* id, std::wstring label, std::vector<std::wstring> options, int value) {
    Row row;
    row.id = id;
    row.kind = RowKind::Choice;
    row.label = std::move(label);
    row.options = std::move(options);
    row.value = value;
    return row;
}

Row ToggleRow(const char* id, std::wstring label, bool on) {
    Row row;
    row.id = id;
    row.kind = RowKind::Toggle;
    row.label = std::move(label);
    row.value = on ? 1 : 0;
    return row;
}

Row SliderRow(const char* id, std::wstring label, int value, int minimum, int maximum, std::wstring unit) {
    Row row;
    row.id = id;
    row.kind = RowKind::Slider;
    row.label = std::move(label);
    row.value = std::clamp(value, minimum, maximum);
    row.minimum = minimum;
    row.maximum = maximum;
    row.unit = std::move(unit);
    return row;
}

Row ButtonRow(const char* id, std::wstring label) {
    Row row;
    row.id = id;
    row.kind = RowKind::Button;
    row.label = std::move(label);
    return row;
}

Row SectionRow(std::wstring label) {
    Row row;
    row.kind = RowKind::Section;
    row.label = std::move(label);
    return row;
}

std::vector<std::wstring> Labels(bool english, std::initializer_list<std::pair<const wchar_t*, const wchar_t*>> options) {
    std::vector<std::wstring> labels;
    labels.reserve(options.size());
    for (const auto& option : options) labels.push_back(Text(english, option.first, option.second));
    return labels;
}

bool Within(int value, int minimum, int maximum) {
    return value >= minimum && value <= maximum;
}

PageCommand Offset(PageCommand first, int offset) {
    return static_cast<PageCommand>(static_cast<int>(first) + offset);
}

bool ReadInteger(const Json& object, const char* key, int& out) {
    const auto found = object.find(key);
    if (found == object.end()) return false;
    if (found->is_number_integer()) {
        out = found->get<int>();
        return true;
    }
    if (!found->is_string()) return false;
    const auto& text = found->get_ref<const std::string&>();
    if (text.empty() || text.size() > 8) return false;
    int value = 0;
    for (const char digit : text) {
        if (digit < '0' || digit > '9') return false;
        value = value * 10 + (digit - '0');
    }
    out = value;
    return true;
}

int Integer(const Json& object, const char* key, int fallback) {
    int value = 0;
    return ReadInteger(object, key, value) ? value : fallback;
}

bool Flag(const Json& object, const char* key, bool fallback) {
    const auto found = object.find(key);
    return found != object.end() && found->is_boolean() ? found->get<bool>() : fallback;
}

std::string Name(const Json& object, const char* key) {
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

const Json& Object(const Json& state, const char* key) {
    const auto found = state.find(key);
    return found != state.end() && found->is_object() ? *found : state;
}

const char* TypeFor(WidgetKind kind) {
    switch (kind) {
        case WidgetKind::Clock: return "settings";
        case WidgetKind::Calendar: return "calendar-settings";
        case WidgetKind::Weather: return "weather-state";
        case WidgetKind::Performance: return "performance-state";
        case WidgetKind::Almanac: return "almanac-state";
        case WidgetKind::Spectrum: return "spectrum-state";
        case WidgetKind::TodayTodo: return "todayTodo-state";
        case WidgetKind::Organizer: return "organizer-state";
        case WidgetKind::Pomodoro: return "pomodoro-state";
        case WidgetKind::Countdown: return "countdown-state";
        case WidgetKind::Moments: return "moments-state";
        case WidgetKind::Dock: return "dock-state";
        case WidgetKind::Radial: return "radial-state";
        case WidgetKind::DynamicIsland: return "dynamicIsland-state";
    }
    return "";
}

// The values of a widget's settings live inside the message, below "clock" and
// "calendar" and at the top level for the rest.
const Json& StateBody(WidgetKind kind, const Json& state) {
    switch (kind) {
        case WidgetKind::Clock: return Object(state, "clock");
        case WidgetKind::Calendar: return Object(state, "calendar");
        default: return state;
    }
}

struct MaterialOption {
    const char* name;
    const wchar_t* chinese;
    const wchar_t* english;
};

const std::vector<MaterialOption>& MaterialOptionsFor(WidgetKind kind) {
    static const std::vector<MaterialOption> noneLiquidFrosted{
        {"none", L"无材质", L"No material"},
        {"liquid-glass", L"液态玻璃", L"Liquid glass"},
        {"frosted-glass", L"磨砂玻璃", L"Frosted glass"}};
    static const std::vector<MaterialOption> solidLiquidFrosted{
        {"solid", L"普通", L"Standard"},
        {"liquid-glass", L"液态玻璃", L"Liquid glass"},
        {"frosted-glass", L"磨砂玻璃", L"Frosted glass"}};
    static const std::vector<MaterialOption> liquidFrostedNone{
        {"liquid-glass", L"液态玻璃", L"Liquid glass"},
        {"frosted-glass", L"磨砂玻璃", L"Frosted glass"},
        {"none", L"无", L"None"}};
    static const std::vector<MaterialOption> blackLiquidFrosted{
        {"none", L"纯黑", L"Black"},
        {"liquid-glass", L"液态玻璃", L"Liquid glass"},
        {"frosted-glass", L"磨砂玻璃", L"Frosted glass"}};
    static const std::vector<MaterialOption> liquidFrosted{
        {"liquid-glass", L"液态玻璃", L"Liquid glass"},
        {"frosted-glass", L"磨砂玻璃", L"Frosted glass"}};
    static const std::vector<MaterialOption> none;
    switch (kind) {
        case WidgetKind::Clock: return noneLiquidFrosted;
        case WidgetKind::Calendar:
        case WidgetKind::TodayTodo: return solidLiquidFrosted;
        case WidgetKind::Dock: return liquidFrostedNone;
        case WidgetKind::DynamicIsland: return blackLiquidFrosted;
        case WidgetKind::Weather:
        case WidgetKind::Performance:
        case WidgetKind::Almanac:
        case WidgetKind::Pomodoro:
        case WidgetKind::Countdown:
        case WidgetKind::Moments:
        case WidgetKind::Radial: return liquidFrosted;
        default: return none;
    }
}

Content Titled(const Json& state, bool english, const wchar_t* chinese, const wchar_t* translated) {
    Content content;
    content.title = Text(english, chinese, translated);
    // With several windows of the kind the settings are those of one of them.
    const int windows = Integer(state, "instances", 1);
    if (windows > 1)
        content.title += Text(english, L" · 组件 ", L" · Widget ") + std::to_wstring(Integer(state, "instance", 1));
    return content;
}

void AddMaterial(Content& content, WidgetKind kind, const Json& body, bool english) {
    const auto& materials = MaterialOptionsFor(kind);
    if (materials.empty()) return;
    int value = 0;
    const std::string current = Name(body, "material");
    for (std::size_t index = 0; index < materials.size(); ++index)
        if (current == materials[index].name) value = static_cast<int>(index);
    std::vector<std::wstring> labels;
    labels.reserve(materials.size());
    for (const auto& material : materials) labels.push_back(Text(english, material.chinese, material.english));
    content.rows.push_back(ChoiceRow(kMaterialRow, Text(english, L"材质", L"Material"), std::move(labels), value));
}

void AddResetAndMore(Content& content, bool english) {
    content.rows.push_back(ButtonRow(kResetRow, Text(english, L"恢复默认设置", L"Restore defaults")));
    content.rows.push_back(ButtonRow(WidgetSettingsMoreRow, Text(english, L"更多设置…", L"More settings…")));
}

void AddStyleChoice(Content& content, bool english, int value, int count) {
    // The page names styles 样式一, 样式二, ... and Style 1, Style 2, ...
    static constexpr const wchar_t* chineseNumbers[] = {L"一", L"二", L"三", L"四"};
    std::vector<std::wstring> labels;
    labels.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        if (english) labels.push_back(L"Style " + std::to_wstring(index + 1));
        else labels.push_back(std::wstring(L"样式") + chineseNumbers[index]);
    }
    content.rows.push_back(ChoiceRow(kStyleRow, Text(english, L"样式", L"Style"), std::move(labels),
        std::clamp(value, 0, count - 1)));
}

Content ClockContent(const Json& state, bool english) {
    const auto& clock = StateBody(WidgetKind::Clock, state);
    auto content = Titled(state, english, L"时间", L"Clock");
    AddMaterial(content, WidgetKind::Clock, clock, english);
    content.rows.push_back(SliderRow(kScaleRow, Text(english, L"大小", L"Size"), Integer(clock, "scale", 100),
        kClockScaleMinimum, kClockScaleMaximum, L"%"));
    AddResetAndMore(content, english);
    return content;
}

Content CalendarContent(const Json& state, bool english) {
    const auto& calendar = StateBody(WidgetKind::Calendar, state);
    auto content = Titled(state, english, L"日历", L"Calendar");
    AddMaterial(content, WidgetKind::Calendar, calendar, english);
    AddResetAndMore(content, english);
    return content;
}

// What the state says the widget shows: a bundled place arrives with its own
// name and parent, the eight legacy ids keep the page's translations.
std::wstring CityName(const Json& state, bool english) {
    const std::string city = Name(state, "city");
    if (city.empty() || city == "auto") return Text(english, L"自动定位", L"Automatic location");
    const std::string label = Name(state, "cityLabel");
    if (!label.empty()) {
        const std::string context = Name(state, "cityContext");
        return context.empty() ? WideUtf8(label) : WideUtf8(context) + L" · " + WideUtf8(label);
    }
    struct Legacy {
        const char* id;
        const wchar_t* chinese;
        const wchar_t* translated;
    };
    static constexpr Legacy kLegacy[] = {
        {"beijing", L"北京", L"Beijing"}, {"shanghai", L"上海", L"Shanghai"},
        {"guangzhou", L"广州", L"Guangzhou"}, {"shenzhen", L"深圳", L"Shenzhen"},
        {"hangzhou", L"杭州", L"Hangzhou"}, {"chengdu", L"成都", L"Chengdu"},
        {"wuhan", L"武汉", L"Wuhan"}, {"nanjing", L"南京", L"Nanjing"}};
    for (const auto& entry : kLegacy)
        if (city == entry.id) return Text(english, entry.chinese, entry.translated);
    return WideUtf8(city);
}

Content WeatherContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"天气", L"Weather");
    // 当前 city, the way back to automatic location, and the search field the
    // window supplies an edit control for. Results are rows of their own.
    content.rows.push_back(SectionRow(Text(english, L"当前：", L"Current: ") + CityName(state, english)));
    content.rows.push_back(ButtonRow(kPlaceAutoRow, Text(english, L"自动定位", L"Automatic location")));
    const std::wstring query = WideUtf8(Name(state, "placeQuery"));
    Row search;
    search.id = WidgetSettingsSearchRow;
    search.kind = RowKind::Input;
    search.label = Text(english, L"城市", L"City");
    search.placeholder = Text(english, L"搜索城市或区县", L"Search city or district");
    search.text = query;
    content.rows.push_back(std::move(search));
    std::size_t shown = 0;
    const auto results = state.find("placeResults");
    if (results != state.end() && results->is_array()) {
        for (const auto& place : *results) {
            if (shown >= kPlaceResultLimit) break;
            const std::string id = Name(place, "id");
            const std::string name = Name(place, "name");
            if (id.empty() || name.empty()) continue;
            std::wstring label = WideUtf8(name);
            const std::string context = Name(place, "context");
            if (!context.empty()) label += L" · " + WideUtf8(context);
            content.rows.push_back(ButtonRow((std::string(kPlacePrefix) + id).c_str(), std::move(label)));
            ++shown;
        }
    }
    if (!query.empty() && shown == 0)
        content.rows.push_back(SectionRow(Text(english, L"没有找到匹配的城市或区县",
            L"No matching city or district")));
    AddMaterial(content, WidgetKind::Weather, state, english);
    AddStyleChoice(content, english, Integer(state, "style", 1) - 1, 4);
    AddResetAndMore(content, english);
    return content;
}

Content PerformanceContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"性能", L"Performance");
    AddMaterial(content, WidgetKind::Performance, state, english);
    AddStyleChoice(content, english, Integer(state, "style", 1) - 1, 3);
    AddResetAndMore(content, english);
    return content;
}

Content AlmanacContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"黄历", L"Almanac");
    AddMaterial(content, WidgetKind::Almanac, state, english);
    AddResetAndMore(content, english);
    return content;
}

Content SpectrumContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"音频频谱", L"Audio spectrum");
    const auto style = Name(state, "style");
    const int styleValue = style == "pulse" ? 0 : style == "waves" ? 2 : 1;
    content.rows.push_back(ChoiceRow(kStyleRow, Text(english, L"音频样式", L"Spectrum style"),
        Labels(english, {{L"样式一", L"Style 1"}, {L"样式二", L"Style 2"}, {L"样式三", L"Style 3"}}), styleValue));
    content.rows.push_back(SliderRow(kScaleRow, Text(english, L"组件大小", L"Widget size"), Integer(state, "scale", 100),
        kClockScaleMinimum, kClockScaleMaximum, L"%"));
    AddResetAndMore(content, english);
    return content;
}

Content TodayTodoContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"今日待办", L"Today’s tasks");
    AddMaterial(content, WidgetKind::TodayTodo, state, english);
    AddResetAndMore(content, english);
    return content;
}

Content PomodoroContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"番茄钟", L"Tomato timer");
    AddMaterial(content, WidgetKind::Pomodoro, state, english);
    AddStyleChoice(content, english, Integer(state, "style", 1) - 1, 2);
    content.rows.push_back(SliderRow(kFocusRow, Text(english, L"专注时长", L"Focus"), Integer(state, "focus", 25),
        kPomodoroFocusMinimum, kPomodoroFocusMaximum, Text(english, L" 分钟", L" min")));
    content.rows.push_back(SliderRow(kShortBreakRow, Text(english, L"短休息", L"Short break"),
        Integer(state, "shortBreak", 5), kPomodoroBreakMinimum, kPomodoroBreakMaximum, Text(english, L" 分钟", L" min")));
    content.rows.push_back(SliderRow(kLongBreakRow, Text(english, L"长休息", L"Long break"),
        Integer(state, "longBreak", 15), kPomodoroBreakMinimum, kPomodoroBreakMaximum, Text(english, L" 分钟", L" min")));
    content.rows.push_back(SliderRow(kRoundsRow, Text(english, L"长休息前的专注次数", L"Focus sessions before a long break"),
        Integer(state, "rounds", 4), kPomodoroRoundsMinimum, kPomodoroRoundsMaximum,
        Text(english, L" 轮", L" rounds")));
    content.rows.push_back(ToggleRow(kAutoStartRow, Text(english, L"自动开始下一段", L"Start the next phase automatically"),
        Flag(state, "autoStart", false)));
    content.rows.push_back(ToggleRow(kSoundRow, Text(english, L"结束时播放提示音", L"Play a sound when a phase ends"),
        Flag(state, "sound", true)));
    AddResetAndMore(content, english);
    return content;
}

Content CountdownContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"倒数日", L"Countdown");
    AddMaterial(content, WidgetKind::Countdown, state, english);
    AddStyleChoice(content, english, Integer(state, "style", 1) - 1, 3);
    content.rows.push_back(ToggleRow(kYearlyRow, Text(english, L"每年重复", L"Repeat every year"),
        Flag(state, "yearly", false)));
    content.rows.push_back(ToggleRow(kCountUpRow, Text(english, L"正数（从这一天起过了多久）",
        L"Count up (how long since the day)"), Name(state, "mode") == "up"));
    AddResetAndMore(content, english);
    return content;
}

Content MomentsContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"时光", L"Moments");
    AddMaterial(content, WidgetKind::Moments, state, english);
    AddStyleChoice(content, english, Integer(state, "style", 1) - 1, 2);
    content.rows.push_back(SliderRow(kIntervalRow, Text(english, L"每张照片停留", L"Time per photo"),
        Integer(state, "interval", 8), kMomentsIntervalMinimum, kMomentsIntervalMaximum,
        Text(english, L" 秒", L" s")));
    content.rows.push_back(ToggleRow(kShuffleRow, Text(english, L"随机顺序", L"Shuffle"), Flag(state, "shuffle", false)));
    AddResetAndMore(content, english);
    return content;
}

Content DockContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"Dock", L"Dock");
    AddMaterial(content, WidgetKind::Dock, state, english);
    content.rows.push_back(SliderRow(kIconScaleRow, Text(english, L"图标大小", L"Icon size"), Integer(state, "iconScale", 100),
        kDockIconScaleMinimum, kDockIconScaleMaximum, L"%"));
    content.rows.push_back(SliderRow(kIconSpacingRow, Text(english, L"图标间距", L"Icon spacing"),
        Integer(state, "iconSpacing", 10), kDockIconSpacingMinimum, kDockIconSpacingMaximum, L" px"));
    const auto position = Name(state, "positionMode");
    const int positionValue = position == "left" ? 1 : position == "right" ? 2 : 0;
    content.rows.push_back(ChoiceRow(kPositionRow, Text(english, L"水平位置", L"Horizontal position"),
        Labels(english, {{L"居中", L"Center"}, {L"居左", L"Left"}, {L"居右", L"Right"}}), positionValue));
    AddResetAndMore(content, english);
    return content;
}

Content RadialContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"轮盘", L"Radial menu");
    AddMaterial(content, WidgetKind::Radial, state, english);
    AddResetAndMore(content, english);
    return content;
}

Content DynamicIslandContent(const Json& state, bool english) {
    auto content = Titled(state, english, L"灵动岛", L"Dynamic Island");
    AddMaterial(content, WidgetKind::DynamicIsland, state, english);
    const auto size = Name(state, "size");
    const int sizeValue = size == "small" ? 0 : size == "large" ? 2 : 1;
    content.rows.push_back(ChoiceRow(kSizeRow, Text(english, L"大小", L"Size"),
        Labels(english, {{L"小", L"Small"}, {L"标准", L"Standard"}, {L"大", L"Large"}}), sizeValue));
    const int shapeValue = Name(state, "shape") == "standard" ? 0 : 1;
    content.rows.push_back(ChoiceRow(kShapeRow, Text(english, L"形态", L"Shape"),
        Labels(english, {{L"标准形态", L"Standard"}, {L"胶囊形态", L"Capsule"}}), shapeValue));
    content.rows.push_back(ToggleRow(kAutoHideRow, Text(english, L"空闲时隐藏", L"Hide when idle"),
        Flag(state, "autoHide", true)));
    content.rows.push_back(ToggleRow(kAutoPopupRow, Text(english, L"播放弹出", L"Pop up on playback"),
        Flag(state, "autoPopupEnabled", false)));
    content.rows.push_back(ButtonRow(kResetRow, Text(english, L"恢复默认外观", L"Restore default appearance")));
    content.rows.push_back(ButtonRow(WidgetSettingsMoreRow, Text(english, L"更多设置…", L"More settings…")));
    return content;
}

std::optional<PageCommand> LiquidCommand(WidgetKind kind) {
    switch (kind) {
        case WidgetKind::Weather: return PageCommand::WeatherLiquidGlass;
        case WidgetKind::Performance: return PageCommand::PerformanceLiquidGlass;
        case WidgetKind::Almanac: return PageCommand::AlmanacLiquidGlass;
        case WidgetKind::Pomodoro: return PageCommand::PomodoroLiquidGlass;
        case WidgetKind::Countdown: return PageCommand::CountdownLiquidGlass;
        case WidgetKind::Moments: return PageCommand::MomentsLiquidGlass;
        case WidgetKind::Radial: return PageCommand::RadialLiquidGlass;
        default: return {};
    }
}

std::optional<PageCommand> FrostedCommand(WidgetKind kind) {
    switch (kind) {
        case WidgetKind::Weather: return PageCommand::WeatherFrostedGlass;
        case WidgetKind::Performance: return PageCommand::PerformanceFrostedGlass;
        case WidgetKind::Almanac: return PageCommand::AlmanacFrostedGlass;
        case WidgetKind::Pomodoro: return PageCommand::PomodoroFrostedGlass;
        case WidgetKind::Countdown: return PageCommand::CountdownFrostedGlass;
        case WidgetKind::Moments: return PageCommand::MomentsFrostedGlass;
        case WidgetKind::Radial: return PageCommand::RadialFrostedGlass;
        default: return {};
    }
}

std::optional<PageCommand> MaterialCommand(WidgetKind kind, int option) {
    switch (kind) {
        case WidgetKind::Clock:
            if (option == 0) return PageCommand::ClockMaterialNone;
            if (option == 1) return PageCommand::ClockMaterialLiquid;
            if (option == 2) return PageCommand::ClockMaterialFrosted;
            return {};
        case WidgetKind::Calendar:
            if (option == 0) return PageCommand::CalendarSolid;
            if (option == 1) return PageCommand::CalendarLiquidGlass;
            if (option == 2) return PageCommand::CalendarFrostedGlass;
            return {};
        case WidgetKind::TodayTodo:
            if (option == 0) return PageCommand::TodayTodoSolid;
            if (option == 1) return PageCommand::TodayTodoLiquidGlass;
            if (option == 2) return PageCommand::TodayTodoFrostedGlass;
            return {};
        case WidgetKind::Dock:
            if (option == 0) return PageCommand::DockLiquidGlass;
            if (option == 1) return PageCommand::DockFrostedGlass;
            if (option == 2) return PageCommand::DockNoMaterial;
            return {};
        case WidgetKind::DynamicIsland:
            if (option == 0) return PageCommand::IslandMaterialNone;
            if (option == 1) return PageCommand::IslandMaterialLiquid;
            if (option == 2) return PageCommand::IslandMaterialFrosted;
            return {};
        default:
            if (option == 0) return LiquidCommand(kind);
            if (option == 1) return FrostedCommand(kind);
            return {};
    }
}

PageCommand ResetCommand(WidgetKind kind) {
    switch (kind) {
        case WidgetKind::Clock: return PageCommand::ClockReset;
        case WidgetKind::Calendar: return PageCommand::CalendarReset;
        case WidgetKind::Weather: return PageCommand::WeatherReset;
        case WidgetKind::Performance: return PageCommand::PerformanceReset;
        case WidgetKind::Almanac: return PageCommand::AlmanacReset;
        case WidgetKind::Spectrum: return PageCommand::SpectrumReset;
        case WidgetKind::TodayTodo: return PageCommand::TodayTodoReset;
        case WidgetKind::Organizer: return PageCommand::OrganizerReset;
        case WidgetKind::Pomodoro: return PageCommand::PomodoroReset;
        case WidgetKind::Countdown: return PageCommand::CountdownReset;
        case WidgetKind::Moments: return PageCommand::MomentsReset;
        case WidgetKind::Dock: return PageCommand::DockReset;
        case WidgetKind::Radial: return PageCommand::RadialReset;
        case WidgetKind::DynamicIsland: return PageCommand::IslandResetAppearance;
    }
    return PageCommand::Invalid;
}

std::optional<PageCommand> StyleCommand(WidgetKind kind, int value) {
    switch (kind) {
        case WidgetKind::Weather:
            return Within(value, 0, 3) ? std::optional<PageCommand>(Offset(PageCommand::WeatherStyle1, value)) : std::nullopt;
        case WidgetKind::Performance:
            if (value == 0) return PageCommand::PerformanceStyle1;
            if (value == 1) return PageCommand::PerformanceStyle2;
            if (value == 2) return PageCommand::PerformanceStyle3;
            return {};
        case WidgetKind::Spectrum:
            return Within(value, 0, 2) ? std::optional<PageCommand>(Offset(PageCommand::SpectrumStylePulse, value)) : std::nullopt;
        case WidgetKind::Pomodoro:
            return Within(value, 0, 1) ? std::optional<PageCommand>(Offset(PageCommand::PomodoroStyleFirst, value)) : std::nullopt;
        case WidgetKind::Countdown:
            return Within(value, 0, 2) ? std::optional<PageCommand>(Offset(PageCommand::CountdownStyleFirst, value)) : std::nullopt;
        case WidgetKind::Moments:
            return Within(value, 0, 1) ? std::optional<PageCommand>(Offset(PageCommand::MomentsStyleFirst, value)) : std::nullopt;
        default:
            return {};
    }
}

std::optional<PageCommand> ChoiceCommand(WidgetKind kind, const std::string& rowId, int value) {
    if (kind == WidgetKind::Dock && rowId == kPositionRow) {
        if (value == 0) return PageCommand::DockPositionModeCenter;
        if (value == 1) return PageCommand::DockPositionModeLeft;
        if (value == 2) return PageCommand::DockPositionModeRight;
        return {};
    }
    if (kind == WidgetKind::DynamicIsland && rowId == kSizeRow) {
        if (value == 0) return PageCommand::IslandSizeSmall;
        if (value == 1) return PageCommand::IslandSizeStandard;
        if (value == 2) return PageCommand::IslandSizeLarge;
        return {};
    }
    if (kind == WidgetKind::DynamicIsland && rowId == kShapeRow) {
        if (value == 0) return PageCommand::IslandShapeStandard;
        if (value == 1) return PageCommand::IslandShapeCapsule;
        return {};
    }
    return {};
}

std::optional<PageCommand> ToggleCommand(WidgetKind kind, const std::string& rowId, int value) {
    const bool on = value != 0;
    if (kind == WidgetKind::Pomodoro) {
        if (rowId == kAutoStartRow) return on ? PageCommand::PomodoroAutoStartOn : PageCommand::PomodoroAutoStartOff;
        if (rowId == kSoundRow) return on ? PageCommand::PomodoroSoundOn : PageCommand::PomodoroSoundOff;
    }
    if (kind == WidgetKind::Countdown) {
        if (rowId == kYearlyRow) return on ? PageCommand::CountdownYearlyOn : PageCommand::CountdownYearlyOff;
        if (rowId == kCountUpRow) return on ? PageCommand::CountdownCountUpOn : PageCommand::CountdownCountUpOff;
    }
    if (kind == WidgetKind::Moments && rowId == kShuffleRow)
        return on ? PageCommand::MomentsShuffleOn : PageCommand::MomentsShuffleOff;
    if (kind == WidgetKind::DynamicIsland) {
        if (rowId == kAutoHideRow) return on ? PageCommand::IslandAutoHideOn : PageCommand::IslandAutoHideOff;
        if (rowId == kAutoPopupRow) return on ? PageCommand::IslandAutoPopupOn : PageCommand::IslandAutoPopupOff;
    }
    return {};
}

std::optional<PageCommand> SliderCommand(WidgetKind kind, const std::string& rowId, int value) {
    switch (kind) {
        case WidgetKind::Clock:
            if (rowId == kScaleRow && Within(value, kClockScaleMinimum, kClockScaleMaximum))
                return Offset(PageCommand::ClockScaleFirst, value - kClockScaleMinimum);
            return {};
        case WidgetKind::Spectrum:
            if (rowId == kScaleRow && Within(value, kClockScaleMinimum, kClockScaleMaximum))
                return Offset(PageCommand::SpectrumSizeFirst, value - kClockScaleMinimum);
            return {};
        case WidgetKind::Dock:
            if (rowId == kIconScaleRow && Within(value, kDockIconScaleMinimum, kDockIconScaleMaximum))
                return Offset(PageCommand::DockIconScaleFirst, value - kDockIconScaleMinimum);
            if (rowId == kIconSpacingRow && Within(value, kDockIconSpacingMinimum, kDockIconSpacingMaximum))
                return Offset(PageCommand::DockIconSpacingFirst, value - kDockIconSpacingMinimum);
            return {};
        case WidgetKind::Pomodoro:
            if (rowId == kFocusRow && Within(value, kPomodoroFocusMinimum, kPomodoroFocusMaximum))
                return Offset(PageCommand::PomodoroFocusFirst, value - kPomodoroFocusMinimum);
            if (rowId == kShortBreakRow && Within(value, kPomodoroBreakMinimum, kPomodoroBreakMaximum))
                return Offset(PageCommand::PomodoroShortBreakFirst, value - kPomodoroBreakMinimum);
            if (rowId == kLongBreakRow && Within(value, kPomodoroBreakMinimum, kPomodoroBreakMaximum))
                return Offset(PageCommand::PomodoroLongBreakFirst, value - kPomodoroBreakMinimum);
            if (rowId == kRoundsRow && Within(value, kPomodoroRoundsMinimum, kPomodoroRoundsMaximum))
                return Offset(PageCommand::PomodoroRoundsFirst, value - kPomodoroRoundsMinimum);
            return {};
        case WidgetKind::Moments:
            if (rowId == kIntervalRow && Within(value, kMomentsIntervalMinimum, kMomentsIntervalMaximum))
                return Offset(PageCommand::MomentsIntervalFirst, value - kMomentsIntervalMinimum);
            return {};
        default:
            return {};
    }
}
}  // namespace

Content WidgetSettingsContent(WidgetKind kind, const std::wstring& state, bool english) {
    Content empty;
    const auto parsed = Json::parse(state.begin(), state.end(), nullptr, false);
    if (!parsed.is_object() || Name(parsed, "type") != TypeFor(kind)) return empty;
    if (!Flag(StateBody(kind, parsed), "running", true)) return empty;
    // The organizer's rows and commands already exist; this panel shows the same.
    if (kind == WidgetKind::Organizer) return OrganizerSettingsContent(state, english);
    switch (kind) {
        case WidgetKind::Clock: return ClockContent(parsed, english);
        case WidgetKind::Calendar: return CalendarContent(parsed, english);
        case WidgetKind::Weather: return WeatherContent(parsed, english);
        case WidgetKind::Performance: return PerformanceContent(parsed, english);
        case WidgetKind::Almanac: return AlmanacContent(parsed, english);
        case WidgetKind::Spectrum: return SpectrumContent(parsed, english);
        case WidgetKind::TodayTodo: return TodayTodoContent(parsed, english);
        case WidgetKind::Pomodoro: return PomodoroContent(parsed, english);
        case WidgetKind::Countdown: return CountdownContent(parsed, english);
        case WidgetKind::Moments: return MomentsContent(parsed, english);
        case WidgetKind::Dock: return DockContent(parsed, english);
        case WidgetKind::Radial: return RadialContent(parsed, english);
        case WidgetKind::DynamicIsland: return DynamicIslandContent(parsed, english);
        case WidgetKind::Organizer: break;
    }
    return empty;
}

std::optional<PageCommand> WidgetSettingsCommand(WidgetKind kind, const std::string& rowId, int value) {
    if (kind == WidgetKind::Organizer) return OrganizerSettingsCommand(rowId, value);
    if (kind == WidgetKind::Weather && rowId == kPlaceAutoRow) return PageCommand::WeatherCityAuto;
    if (rowId == kResetRow) return ResetCommand(kind);
    if (rowId == kMaterialRow) return MaterialCommand(kind, value);
    if (rowId == kStyleRow) return StyleCommand(kind, value);
    if (const auto choice = ChoiceCommand(kind, rowId, value)) return choice;
    if (const auto toggle = ToggleCommand(kind, rowId, value)) return toggle;
    return SliderCommand(kind, rowId, value);
}

bool WidgetSettingsMatches(WidgetKind kind, const std::wstring& message) {
    const std::string type = TypeFor(kind);
    const std::wstring token = L"\"type\":\"" + Wide(type.c_str()) + L"\"";
    return message.find(token) != std::wstring::npos;
}

std::optional<std::string> WidgetSettingsPlace(WidgetKind kind, const std::string& rowId) {
    if (kind != WidgetKind::Weather) return {};
    const std::string_view prefix(kPlacePrefix);
    if (rowId.size() <= prefix.size() || rowId.compare(0, prefix.size(), prefix) != 0) return {};
    return rowId.substr(prefix.size());
}

}  // namespace sillune::shell
