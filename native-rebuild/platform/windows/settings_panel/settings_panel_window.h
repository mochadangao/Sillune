#pragma once
#include "core/settings_panel/settings_panel.h"
#include <windows.h>
#include <functional>
#include <memory>
#include <string>

namespace sillune::platform::windows {
// A small native window of settings rows (core/settings_panel), opened next to
// the desktop widget it belongs to. It draws and takes input only: a change is
// reported to the host, which applies it and answers with Update. Opening it
// starts no browser and no other process.
// UI thread only, and that thread must be a COM apartment (the canvas it draws
// with needs one), as the shell's is.
class SettingsPanelWindow final {
public:
    // rowId: the Row::id operated. value: 0 or 1 for a toggle, the chosen
    // slider value, the chosen option index, 1 for a button.
    using ChangeHandler = std::function<void(const std::string& rowId, int value)>;
    // The text an Input row holds after the user edited it.
    using TextChangeHandler = std::function<void(const std::string& rowId, const std::wstring& text)>;
    SettingsPanelWindow();
    ~SettingsPanelWindow();
    SettingsPanelWindow(const SettingsPanelWindow&) = delete;
    SettingsPanelWindow& operator=(const SettingsPanelWindow&) = delete;
    // Posted to an open panel when a mouse button goes down outside it (the
    // desktop, another widget, another application): the panel then closes,
    // the way a menu does. Tests post it directly to exercise the dismissal.
    static constexpr UINT DismissMessage = WM_APP + 0x6fa;
    // Opens the panel beside anchor (screen pixels), kept inside that
    // monitor's work area; a panel already open is replaced. policyOwner is the
    // widget the settings belong to: the window layer policy hides the panel
    // whenever it hides that widget. False when no window could be created,
    // in which case nothing is shown and changed is never called.
    bool Show(HINSTANCE instance, HWND policyOwner, POINT anchor, settings_panel::Content content,
        ChangeHandler changed, TextChangeHandler textChanged = {});
    // What an open panel shows from now on, in its current place. A slider the
    // user is dragging keeps the dragged value. Ignored while closed.
    void Update(settings_panel::Content content);
    void Close();
    bool IsOpen() const noexcept;
    HWND Handle() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace sillune::platform::windows
