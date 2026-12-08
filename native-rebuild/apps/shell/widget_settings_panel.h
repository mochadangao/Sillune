#pragma once
#include "core/settings_panel/settings_panel.h"
#include "core/ui/page_bridge.h"
#include <optional>
#include <string>

// The native settings panel every desktop widget's "打开设置" shows: the few
// settings a widget is usually adjusted for, at once and without starting the
// WebView manager. Each kind reads the same "<type>-state" message its settings
// page receives, and every row stands for the same page command, so the
// sessions behind the panel are unchanged.
//
// The organizer keeps its own rows (organizer_settings_panel.h); this module
// delegates to them so one panel model serves every widget.
namespace sillune::shell {

enum class WidgetKind {
    Clock,
    Calendar,
    Weather,
    Performance,
    Almanac,
    Spectrum,
    TodayTodo,
    Organizer,
    Pomodoro,
    Countdown,
    Moments,
    Dock,
    Radial,
    DynamicIsland,
};

// The row that opens the widget's full settings page in the manager. It is the
// organizer's "more" row too, and stands for no page command.
inline constexpr char WidgetSettingsMoreRow[] = "more";
// The weather panel's city search field; its text changes are reported
// separately from the rows above.
inline constexpr char WidgetSettingsSearchRow[] = "search";

// The rows for one widget's state message. Empty when the message is not that
// widget's readable state, or when the widget it describes is not running:
// there is then nothing to show.
settings_panel::Content WidgetSettingsContent(WidgetKind kind, const std::wstring& state, bool english);

// The page command a changed row stands for. Nothing for WidgetSettingsMoreRow,
// an unknown row or a value outside the row's range.
std::optional<ui::PageCommand> WidgetSettingsCommand(WidgetKind kind, const std::string& rowId, int value);

// The bundled place id a "place:<id>" row selects ("cn-110108"); nothing for
// other rows. The weather session answers it, not the page command bridge.
std::optional<std::string> WidgetSettingsPlace(WidgetKind kind, const std::string& rowId);

// Whether the message is the kind's state, so an open panel can follow it.
bool WidgetSettingsMatches(WidgetKind kind, const std::wstring& message);

}  // namespace sillune::shell
