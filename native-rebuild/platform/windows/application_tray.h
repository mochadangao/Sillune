#pragma once
#include "platform/windows/tray_panel.h"
#include <windows.h>
#include <functional>
#include <deque>
#include <string>
namespace sillune::platform::windows {
class ApplicationTray final {
public:
    // panelState supplies what the right-click panel draws; an empty one shows
    // the panel with nothing switched on.
    bool Create(HINSTANCE instance, std::function<void(TrayAction)> handler,
        std::function<void(const std::wstring&)> loginCallback = {},
        std::function<void()> heartbeat = {},
        std::function<TrayPanelState()> panelState = {});
    bool ShowDiagnosticNotice(bool english);
    // A warning balloon; clicking it opens Settings > Report a problem.
    bool ShowNotice(const std::wstring& title, const std::wstring& text);
    HWND Window() const { return window_; }
    ~ApplicationTray();
private:
    HWND window_ = nullptr;
    std::function<void(TrayAction)> handler_;
    std::function<void(const std::wstring&)> loginCallback_;
    std::function<void()> heartbeat_;
    std::function<TrayPanelState()> panelState_;
    std::deque<std::wstring> pendingLogins_;
    bool AddIcon();
    static LRESULT CALLBACK WindowProc(HWND,UINT,WPARAM,LPARAM);
};
}
