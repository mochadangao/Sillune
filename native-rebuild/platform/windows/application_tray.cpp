#include "platform/windows/application_tray.h"
#include "platform/windows/sillune_window_ids.h"
#include "platform/windows/sillune_resource.h"
#include <shellapi.h>
#include <utility>
namespace sillune::platform::windows {
namespace {
constexpr UINT kTrayMessage = WM_APP + 41;
constexpr UINT_PTR kHeartbeatTimer = 0x7b5;
constexpr const wchar_t* kTrayClass = sillune::window_ids::TrayClass;
}
bool ApplicationTray::AddIcon() {
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon); icon.hWnd = window_; icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; icon.uCallbackMessage = kTrayMessage;
    icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_SILLUNE_APP));
    lstrcpynW(icon.szTip, L"Sillune", static_cast<int>(sizeof(icon.szTip)/sizeof(wchar_t)));
    iconAdded_ = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    return iconAdded_;
}
bool ApplicationTray::ShowDiagnosticNotice(bool english) {
    if(!window_)return false;
    NOTIFYICONDATAW notice{};
    notice.cbSize=sizeof(notice);notice.hWnd=window_;notice.uID=1;
    notice.uFlags=NIF_INFO;notice.dwInfoFlags=NIIF_WARNING;
    lstrcpynW(notice.szInfoTitle,english?L"Sillune diagnostics":L"Sillune 诊断提醒",
        static_cast<int>(sizeof(notice.szInfoTitle)/sizeof(wchar_t)));
    lstrcpynW(notice.szInfo,english
        ?L"A desktop effect may not be working. Open Diagnostics & maintenance for details."
        :L"桌面效果可能未按设置生效，点击此处查看诊断与维护。",
        static_cast<int>(sizeof(notice.szInfo)/sizeof(wchar_t)));
    return Shell_NotifyIconW(NIM_MODIFY,&notice)!=FALSE;
}
bool ApplicationTray::ShowNotice(const std::wstring& title, const std::wstring& text) {
    if(!window_)return false;
    NOTIFYICONDATAW notice{};
    notice.cbSize=sizeof(notice);notice.hWnd=window_;notice.uID=1;
    notice.uFlags=NIF_INFO;notice.dwInfoFlags=NIIF_WARNING;
    lstrcpynW(notice.szInfoTitle,title.c_str(),static_cast<int>(sizeof(notice.szInfoTitle)/sizeof(wchar_t)));
    lstrcpynW(notice.szInfo,text.c_str(),static_cast<int>(sizeof(notice.szInfo)/sizeof(wchar_t)));
    return Shell_NotifyIconW(NIM_MODIFY,&notice)!=FALSE;
}
bool ApplicationTray::Create(HINSTANCE instance, std::function<void(TrayAction)> handler,
    std::function<void()> heartbeat, std::function<TrayPanelState()> panelState) {
    handler_ = std::move(handler);
    heartbeat_ = std::move(heartbeat);
    panelState_ = std::move(panelState);
    WNDCLASSW wc{}; wc.hInstance=instance; wc.lpfnWndProc=WindowProc; wc.lpszClassName=kTrayClass;
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    window_=CreateWindowExW(WS_EX_TOOLWINDOW,kTrayClass,L"Sillune background",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,this);
    if (!window_) return false;
    // A missing notification area at sign-in is transient: the message loop
    // must start so TaskbarCreated and the heartbeat can add the icon later.
    const bool iconAdded=AddIcon();
    if(heartbeat_||!iconAdded)SetTimer(window_,kHeartbeatTimer,5000,nullptr);
    return true;
}
ApplicationTray::~ApplicationTray() {
    if (!window_) return;
    NOTIFYICONDATAW icon{}; icon.cbSize=sizeof(icon); icon.hWnd=window_; icon.uID=1;
    Shell_NotifyIconW(NIM_DELETE,&icon); DestroyWindow(window_);
}
LRESULT CALLBACK ApplicationTray::WindowProc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam) {
    if(message==WM_NCCREATE) SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));
    auto* self=reinterpret_cast<ApplicationTray*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd,message,wparam,lparam);
    if (message == RegisterWindowMessageW(L"TaskbarCreated")) {
        self->AddIcon();
        if(!self->heartbeat_) {
            if(self->iconAdded_)KillTimer(hwnd,kHeartbeatTimer);
            else SetTimer(hwnd,kHeartbeatTimer,5000,nullptr);
        }
        return 0;
    }
    if(message==WM_TIMER&&wparam==kHeartbeatTimer) {
        if(!self->iconAdded_) {
            self->AddIcon();
            // The timer exists only for the missing-icon retry when there is no
            // heartbeat callback; stop it once the shell accepted the icon.
            if(self->iconAdded_&&!self->heartbeat_)KillTimer(hwnd,kHeartbeatTimer);
        }
        if(self->heartbeat_)self->heartbeat_();
        return 0;
    }
    if (message == sillune::window_ids::TrayOpenMessage) { if (self->handler_) self->handler_(TrayAction::Open); return 0; }
    if (message == kTrayMessage) {
        if (lparam == WM_LBUTTONDBLCLK) { if(self->handler_) self->handler_(TrayAction::Open); }
        else if(lparam == NIN_BALLOONUSERCLICK) { if(self->handler_) self->handler_(TrayAction::OpenDiagnostics); }
        else if(lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
            POINT point{}; GetCursorPos(&point); SetForegroundWindow(hwnd);
            const auto action=ShowTrayPanel(hwnd,point,self->panelState_,self->handler_);
            PostMessageW(hwnd,WM_NULL,0,0);
            // The panel's own loop consumed the shell's wake message for the
            // commands it ran in place; ask for one more so queued work drains.
            PostThreadMessageW(GetCurrentThreadId(),sillune::window_ids::ShellWakeMessage,0,0);
            if (self->handler_ && action) self->handler_(*action);
        }
        return 0;
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}
}
