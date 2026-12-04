#include "apps/shell/organizer_settings_panel.h"
#include <algorithm>
#include <iostream>

// The organizer's native settings panel shows what the organizer-state message
// says, and every row stands for exactly the page command the settings page
// sends for the same control.
namespace {
using namespace sillune;
using shell::OrganizerSettingsCommand;
using shell::OrganizerSettingsContent;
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

constexpr wchar_t kFrostedState[] =
    LR"({"version":1,"type":"organizer-state","material":"frosted-glass","iconScale":73,"iconSpacing":12,)"
    LR"("showNames":false,"collectNew":true,"instances":1,"instance":1})";
constexpr wchar_t kSecondWindowState[] =
    LR"({"version":1,"type":"organizer-state","material":"liquid-glass","iconScale":120,"iconSpacing":0,)"
    LR"("showNames":true,"collectNew":false,"instances":3,"instance":2})";

void CheckContent() {
    const auto frosted = OrganizerSettingsContent(kFrostedState, false);
    Check(frosted.title == L"图标收纳", "one organizer window needs no window number in the title");
    const auto* material = Find(frosted, "material");
    Check(material && material->kind == settings_panel::RowKind::Choice && material->options.size() == 2 &&
        material->value == 1, "frosted glass selects the second material option");
    const auto* scale = Find(frosted, "iconScale");
    Check(scale && scale->value == 73 && scale->minimum == 50 && scale->maximum == 120 && scale->unit == L"%",
        "icon size shows the reported value within the page's range");
    const auto* spacing = Find(frosted, "iconSpacing");
    Check(spacing && spacing->value == 12 && spacing->minimum == 0 && spacing->maximum == 24, "icon spacing likewise");
    const auto* names = Find(frosted, "showNames");
    const auto* collect = Find(frosted, "collectNew");
    Check(names && names->value == 0 && collect && collect->value == 1, "toggles show the reported switches");
    Check(Find(frosted, "reset") && Find(frosted, shell::OrganizerSettingsMoreRow), "reset and the full page are offered");

    const auto second = OrganizerSettingsContent(kSecondWindowState, true);
    Check(second.title == L"Icon organizer · Widget 2", "with several windows the title names the one shown");
    Check(Find(second, "material")->value == 0 && Find(second, "collectNew")->value == 0, "the second state is read as well");
    Check(Find(second, "iconScale")->label == L"Icon size", "English captions follow the language");

    Check(OrganizerSettingsContent(L"not json", false).rows.empty(), "an unreadable message shows nothing");
    Check(OrganizerSettingsContent(LR"({"type":"dock-state"})", false).rows.empty(), "another module's state shows nothing");
}

void CheckCommands() {
    using ui::PageCommand;
    using ui::ParsePageCommand;
    // The page protocol is the reference: a row must send what the page sends.
    Check(OrganizerSettingsCommand("material", 0) == ParsePageCommand(L"v1|organizer|material|liquid-glass"), "liquid glass");
    Check(OrganizerSettingsCommand("material", 1) == ParsePageCommand(L"v1|organizer|material|frosted-glass"), "frosted glass");
    Check(OrganizerSettingsCommand("iconScale", 50) == ParsePageCommand(L"v1|organizer|iconScale|50"), "smallest icon size");
    Check(OrganizerSettingsCommand("iconScale", 73) == ParsePageCommand(L"v1|organizer|iconScale|73"), "an icon size in between");
    Check(OrganizerSettingsCommand("iconScale", 120) == ParsePageCommand(L"v1|organizer|iconScale|120"), "largest icon size");
    Check(OrganizerSettingsCommand("iconSpacing", 0) == ParsePageCommand(L"v1|organizer|iconSpacing|0"), "no icon spacing");
    Check(OrganizerSettingsCommand("iconSpacing", 24) == ParsePageCommand(L"v1|organizer|iconSpacing|24"), "widest icon spacing");
    Check(OrganizerSettingsCommand("showNames", 1) == ParsePageCommand(L"v1|organizer|showNames|true"), "icon names on");
    Check(OrganizerSettingsCommand("showNames", 0) == ParsePageCommand(L"v1|organizer|showNames|false"), "icon names off");
    Check(OrganizerSettingsCommand("collectNew", 1) == ParsePageCommand(L"v1|organizer|collectNew|true"), "collect new icons on");
    Check(OrganizerSettingsCommand("collectNew", 0) == ParsePageCommand(L"v1|organizer|collectNew|false"), "collect new icons off");
    Check(OrganizerSettingsCommand("reset", 1) == ParsePageCommand(L"v1|organizer|reset"), "restore defaults");
    Check(ParsePageCommand(L"v1|organizer|reset") != PageCommand::Invalid, "the reference commands themselves parse");

    Check(!OrganizerSettingsCommand("iconScale", 49) && !OrganizerSettingsCommand("iconScale", 121), "an icon size out of range is refused");
    Check(!OrganizerSettingsCommand("iconSpacing", -1) && !OrganizerSettingsCommand("iconSpacing", 25), "so is a spacing out of range");
    Check(!OrganizerSettingsCommand("material", 2), "so is an unknown material");
    Check(!OrganizerSettingsCommand(shell::OrganizerSettingsMoreRow, 1), "the full page row is no page command");
    Check(!OrganizerSettingsCommand("unknown", 1), "an unknown row is no page command");
}
}  // namespace

int main() {
    CheckContent();
    CheckCommands();
    if (passed) std::cout << "PASS organizer settings panel: content from state, commands equal to the page protocol\n";
    return passed ? 0 : 1;
}
