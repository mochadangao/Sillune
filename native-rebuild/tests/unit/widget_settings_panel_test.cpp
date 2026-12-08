#include "apps/shell/widget_settings_panel.h"
#include <algorithm>
#include <iostream>

// Every widget's native settings panel shows what that widget's state message
// says, and every row stands for exactly the page command the settings page
// sends for the same control.
namespace {
using namespace sillune;
using shell::WidgetSettingsCommand;
using shell::WidgetSettingsContent;
using shell::WidgetSettingsMatches;
using shell::WidgetSettingsPlace;
using shell::WidgetKind;
bool passed = true;
void Check(bool ok, const char* reason) {
    if (ok) return;
    passed = false;
    std::cerr << "FAIL: " << reason << '\n';
}

const settings_panel::Row* Find(const settings_panel::Content& content, const char* id) {
    const auto found = std::find_if(content.rows.begin(), content.rows.end(),
        [id](const settings_panel::Row& row) { return row.id == id; });
    return found == content.rows.end() ? nullptr : &*found;
}

constexpr wchar_t kWeather[] =
    LR"({"version":1,"type":"weather-state","enabled":true,"running":true,"material":"frosted-glass",)"
    LR"("style":"3","city":"auto","instances":2,"instance":1})";
constexpr wchar_t kClock[] =
    LR"({"version":1,"type":"settings","clock":{"enabled":true,"running":true,"material":"none","scale":120},)"
    LR"("instances":1,"instance":1})";
constexpr wchar_t kPomodoro[] =
    LR"({"version":1,"type":"pomodoro-state","enabled":true,"running":true,"material":"liquid-glass",)"
    LR"("style":"2","focus":30,"shortBreak":5,"longBreak":15,"rounds":4,"autoStart":true,"sound":false})";
constexpr wchar_t kDock[] =
    LR"({"version":1,"type":"dock-state","enabled":true,"running":true,"material":"none",)"
    LR"("iconScale":73,"iconSpacing":10,"positionMode":"left"})";
constexpr wchar_t kIsland[] =
    LR"({"version":1,"type":"dynamicIsland-state","enabled":true,"running":true,"material":"liquid-glass",)"
    LR"("size":"large","shape":"capsule","autoHide":false,"autoPopupEnabled":true})";
constexpr wchar_t kCalendar[] =
    LR"({"version":1,"type":"calendar-settings","calendar":{"enabled":true,"running":true,"material":"solid"}})";
constexpr wchar_t kWeatherSearch[] =
    LR"({"version":1,"type":"weather-state","running":true,"material":"liquid-glass","style":"1",)"
    LR"("city":"cn-110108","cityLabel":"海淀区","cityContext":"北京市","placeQuery":"海淀",)"
    LR"("placeResults":[{"id":"cn-110108","name":"海淀区","context":"北京市"},)"
    LR"({"id":"cn-110000","name":"北京市","context":""}]})";

void CheckWeather() {
    const auto content = WidgetSettingsContent(WidgetKind::Weather, kWeather, false);
    Check(content.title == L"天气 · 组件 1", "several weather windows name the shown one");
    const auto* material = Find(content, "material");
    Check(material && material->kind == settings_panel::RowKind::Choice && material->options.size() == 2 &&
        material->value == 1, "frosted glass selects the second material");
    const auto* style = Find(content, "style");
    Check(style && style->options.size() == 4 && style->value == 2, "样式三 selects the third style");
    Check(Find(content, "reset") && Find(content, shell::WidgetSettingsMoreRow), "reset and the full page are offered");

    Check(WidgetSettingsCommand(WidgetKind::Weather, "style", 3) ==
        ui::ParsePageCommand(L"v1|weather|style|4"), "a style row sends the page's style command");
    Check(WidgetSettingsCommand(WidgetKind::Weather, "material", 0) ==
        ui::ParsePageCommand(L"v1|weather|material|liquid-glass"), "liquid glass is the first option");
    Check(WidgetSettingsCommand(WidgetKind::Weather, "reset", 1) ==
        ui::ParsePageCommand(L"v1|weather|reset"), "restore defaults");
    Check(!WidgetSettingsCommand(WidgetKind::Weather, shell::WidgetSettingsMoreRow, 1), "the full page row is no command");
    Check(!WidgetSettingsCommand(WidgetKind::Weather, "style", 4), "an unknown style is refused");

    Check(WidgetSettingsContent(WidgetKind::Weather,
        LR"({"version":1,"type":"weather-state","running":false})", false).rows.empty(),
        "a stopped widget shows no panel");
    Check(WidgetSettingsContent(WidgetKind::Weather, L"not json", false).rows.empty(), "unreadable state shows nothing");
    Check(WidgetSettingsContent(WidgetKind::Weather, kClock, false).rows.empty(), "another module's state shows nothing");
    Check(WidgetSettingsMatches(WidgetKind::Weather, kWeather), "the panel follows its own state");
    Check(!WidgetSettingsMatches(WidgetKind::Weather, kClock), "and not another module's");
}

void CheckWeatherSearch() {
    const auto content = WidgetSettingsContent(WidgetKind::Weather, kWeatherSearch, false);
    const auto* search = Find(content, shell::WidgetSettingsSearchRow);
    Check(search && search->kind == settings_panel::RowKind::Input && search->text == L"海淀" &&
        search->placeholder == L"搜索城市或区县", "the search field shows the query the session echoed");
    const auto* place = Find(content, "place:cn-110108");
    Check(place && place->kind == settings_panel::RowKind::Button && place->label == L"海淀区 · 北京市",
        "a result names the place and its parent");
    Check(Find(content, "place:cn-110000") && Find(content, "place:cn-110000")->label == L"北京市",
        "a municipality needs no parent");
    const auto current = std::find_if(content.rows.begin(), content.rows.end(), [](const settings_panel::Row& row) {
        return row.kind == settings_panel::RowKind::Section && row.label == L"当前：北京市 · 海淀区";
    });
    Check(current != content.rows.end(), "the panel names the city it shows");

    Check(WidgetSettingsPlace(WidgetKind::Weather, "place:cn-110108") == std::optional<std::string>("cn-110108"),
        "a result row names the bundled place");
    Check(!WidgetSettingsPlace(WidgetKind::Weather, "place:"), "an empty place id is refused");
    Check(!WidgetSettingsPlace(WidgetKind::Weather, "material"), "other rows are no place");
    Check(!WidgetSettingsPlace(WidgetKind::Clock, "place:cn-110108"), "another widget has no place rows");
    Check(!WidgetSettingsCommand(WidgetKind::Weather, "place:cn-110108", 1),
        "a result row is not a page command");
    Check(WidgetSettingsCommand(WidgetKind::Weather, "autoPlace", 1) ==
        ui::ParsePageCommand(L"v1|weather|city|auto"), "automatic location is the page's city command");

    // A query with no match says so, and the field keeps what was typed.
    const auto empty = WidgetSettingsContent(WidgetKind::Weather,
        LR"({"version":1,"type":"weather-state","running":true,"placeQuery":"不存在"})", false);
    const auto* typed = Find(empty, shell::WidgetSettingsSearchRow);
    Check(typed && typed->text == L"不存在", "a rejected query stays in the field");
    Check(std::any_of(empty.rows.begin(), empty.rows.end(), [](const settings_panel::Row& row) {
        return row.label == L"没有找到匹配的城市或区县";
    }), "no match is said, not left blank");

    // More places than the panel shows are cut; the panel does not scroll.
    std::wstring many = LR"({"version":1,"type":"weather-state","running":true,"placeQuery":"区","placeResults":[)";
    for (int index = 0; index < 8; ++index) {
        if (index) many += L",";
        many += LR"({"id":"cn-11010)" + std::to_wstring(index) + LR"(","name":"区)" +
            std::to_wstring(index) + LR"(","context":"市"})";
    }
    many += L"]}";
    const auto capped = WidgetSettingsContent(WidgetKind::Weather, many, false);
    const auto places = std::count_if(capped.rows.begin(), capped.rows.end(), [](const settings_panel::Row& row) {
        return row.id.rfind("place:", 0) == 0;
    });
    Check(places == 5, "at most five results fit the panel");
}

void CheckClock() {
    const auto content = WidgetSettingsContent(WidgetKind::Clock, kClock, true);
    Check(content.title == L"Clock", "one clock needs no window number");
    Check(Find(content, "material")->value == 0, "no material is the first option");
    const auto* scale = Find(content, "scale");
    Check(scale && scale->value == 120 && scale->minimum == 50 && scale->maximum == 300 && scale->unit == L"%",
        "the size slider shows the reported percent");
    Check(WidgetSettingsCommand(WidgetKind::Clock, "scale", 90) ==
        ui::ParsePageCommand(L"v1|clock|scale|90"), "a size sends the page's clock scale command");
    Check(!WidgetSettingsCommand(WidgetKind::Clock, "scale", 49) &&
        !WidgetSettingsCommand(WidgetKind::Clock, "scale", 301), "a size out of range is refused");
    Check(WidgetSettingsCommand(WidgetKind::Clock, "material", 2) ==
        ui::ParsePageCommand(L"v1|clock|material|frosted-glass"), "frosted glass");
}

void CheckPomodoro() {
    const auto content = WidgetSettingsContent(WidgetKind::Pomodoro, kPomodoro, false);
    Check(content.title == L"番茄钟", "the timer panel is titled");
    Check(Find(content, "style")->value == 1, "样式二");
    Check(Find(content, "focus")->value == 30 && Find(content, "shortBreak")->value == 5 &&
        Find(content, "longBreak")->value == 15 && Find(content, "rounds")->value == 4, "the lengths are shown");
    Check(Find(content, "autoStart")->value == 1 && Find(content, "sound")->value == 0, "the switches are shown");
    Check(Find(content, "focus")->maximum == 120 && Find(content, "rounds")->minimum == 2, "the page's ranges");
    Check(WidgetSettingsCommand(WidgetKind::Pomodoro, "focus", 30) ==
        ui::ParsePageCommand(L"v1|pomodoro|focus|30"), "a focus length sends the page's command");
    Check(WidgetSettingsCommand(WidgetKind::Pomodoro, "rounds", 4) ==
        ui::ParsePageCommand(L"v1|pomodoro|rounds|4"), "so do the rounds");
    Check(WidgetSettingsCommand(WidgetKind::Pomodoro, "autoStart", 1) ==
        ui::ParsePageCommand(L"v1|pomodoro|autoStart|true"), "and the switches");
    Check(!WidgetSettingsCommand(WidgetKind::Pomodoro, "focus", 121) &&
        !WidgetSettingsCommand(WidgetKind::Pomodoro, "rounds", 1), "values out of range are refused");
}

void CheckDock() {
    const auto content = WidgetSettingsContent(WidgetKind::Dock, kDock, false);
    Check(Find(content, "material")->value == 2, "no material is the dock's third option");
    Check(Find(content, "iconScale")->value == 73 && Find(content, "iconSpacing")->value == 10, "icon size and spacing");
    Check(Find(content, "position")->value == 1, "a left dock selects the left option");
    Check(WidgetSettingsCommand(WidgetKind::Dock, "position", 1) ==
        ui::ParsePageCommand(L"v1|dock|positionMode|left"), "a position sends the page's mode command");
    Check(WidgetSettingsCommand(WidgetKind::Dock, "iconSpacing", 10) ==
        ui::ParsePageCommand(L"v1|dock|iconSpacing|10"), "so does icon spacing");
    Check(!WidgetSettingsCommand(WidgetKind::Dock, "iconSpacing", 3), "a spacing below the page's minimum is refused");
}

void CheckIsland() {
    const auto content = WidgetSettingsContent(WidgetKind::DynamicIsland, kIsland, false);
    Check(Find(content, "size")->value == 2 && Find(content, "shape")->value == 1, "a large capsule");
    Check(Find(content, "autoHide")->value == 0 && Find(content, "autoPopup")->value == 1, "the display switches");
    Check(WidgetSettingsCommand(WidgetKind::DynamicIsland, "size", 0) ==
        ui::ParsePageCommand(L"v1|dynamicIsland|size|small"), "a size sends the island's size command");
    Check(WidgetSettingsCommand(WidgetKind::DynamicIsland, "shape", 1) ==
        ui::ParsePageCommand(L"v1|dynamicIsland|shape|capsule"), "a shape sends the island's shape command");
    Check(WidgetSettingsCommand(WidgetKind::DynamicIsland, "autoPopup", 1) ==
        ui::ParsePageCommand(L"v1|dynamicIsland|autoPopupEnabled|true"), "and a switch its switch command");
    Check(WidgetSettingsCommand(WidgetKind::DynamicIsland, "reset", 1) ==
        ui::ParsePageCommand(L"v1|dynamicIsland|resetAppearance"), "restore appearance");
}

void CheckCalendarAndOrganizer() {
    const auto calendar = WidgetSettingsContent(WidgetKind::Calendar, kCalendar, false);
    Check(calendar.title == L"日历" && Find(calendar, "material")->value == 0, "the calendar's standard material");
    Check(WidgetSettingsCommand(WidgetKind::Calendar, "material", 0) ==
        ui::ParsePageCommand(L"v1|calendar|material|solid"), "standard is the first calendar option");

    // The organizer's own rows and commands are reused unchanged.
    const auto organizer = WidgetSettingsContent(WidgetKind::Organizer,
        LR"({"version":1,"type":"organizer-state","running":true,"material":"frosted-glass","iconScale":73,"instances":1,"instance":1})",
        true);
    Check(Find(organizer, "iconScale") && Find(organizer, "collectNew"), "the organizer keeps all its rows");
    Check(WidgetSettingsCommand(WidgetKind::Organizer, "iconScale", 73) ==
        ui::ParsePageCommand(L"v1|organizer|iconScale|73"), "and its own command mapping");
}
}  // namespace

int main() {
    CheckWeather();
    CheckWeatherSearch();
    CheckClock();
    CheckPomodoro();
    CheckDock();
    CheckIsland();
    CheckCalendarAndOrganizer();
    if (passed) std::cout << "PASS widget settings panel: rows from state, commands equal to the page protocol\n";
    return passed ? 0 : 1;
}
