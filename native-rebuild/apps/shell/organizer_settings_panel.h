#pragma once
#include "core/settings_panel/settings_panel.h"
#include "core/ui/page_bridge.h"
#include <optional>
#include <string>

// The icon organizer's native settings panel: the settings its "打开设置" shows
// at once, without the WebView manager. It reads the same organizer-state
// message the settings page gets (OrganizerSession::State) and stands for the
// same page commands, so the session behind it is unchanged.
namespace sillune::shell {

// The row that opens the organizer's full settings page (glass tuning, the
// feature description) in the manager. It stands for no page command.
inline constexpr char OrganizerSettingsMoreRow[] = "more";

// The rows for one organizer-state message. No rows when the message is not a
// readable organizer state: there is then nothing to show.
settings_panel::Content OrganizerSettingsContent(const std::wstring& organizerState, bool english);

// The page command a changed row stands for. Nothing for OrganizerSettingsMoreRow,
// an unknown row or a value outside the row's range.
std::optional<ui::PageCommand> OrganizerSettingsCommand(const std::string& rowId, int value);

}  // namespace sillune::shell
