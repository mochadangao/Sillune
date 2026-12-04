// Where an icon dragged out of the organizer may be dropped: over Sillune's own
// windows only those that take files count as a target.
#include "platform/windows/sillune_window_ids.h"
#include "platform/windows/organizer/shell_drag.h"
#include <windows.h>
#include <cstdlib>
#include <iostream>
namespace {
void Expect(bool ok,const char* message){if(!ok){std::cerr<<"FAIL: "<<message<<'\n';std::exit(1);}}
}
int main(){
    using namespace sillune::platform::windows;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW windowClass{};windowClass.lpfnWndProc=DefWindowProcW;windowClass.hInstance=GetModuleHandleW(nullptr);
    windowClass.lpszClassName=L"SilluneDragTargetTest";
    Expect(RegisterClassW(&windowClass)!=0,"window class");
    // A small window of this process, above everything; somewhere nothing else topmost is.
    HWND window=nullptr;POINT inside{};
    for(const POINT place:{POINT{240,240},POINT{520,360},POINT{120,520},POINT{760,200}}){
        window=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,windowClass.lpszClassName,L"",WS_POPUP,
            place.x,place.y,80,80,nullptr,nullptr,windowClass.hInstance,nullptr);
        Expect(window!=nullptr,"window");
        ShowWindow(window,SW_SHOWNOACTIVATE);UpdateWindow(window);
        inside={place.x+40,place.y+40};
        if(GetAncestor(WindowFromPoint(inside),GA_ROOT)==window)break;
        DestroyWindow(window);window=nullptr;
    }
    Expect(window!=nullptr,"a place on screen where the test window is on top");
    Expect(!OverDesktop(inside),"a Sillune window is not the desktop");
    Expect(!OverProgram(inside),"an ordinary Sillune window (a clock, the Dock) is not a place to drop an icon");
    SetPropW(window,sillune::window_ids::FileDropProp,reinterpret_cast<HANDLE>(1));
    Expect(OverProgram(inside),"a Sillune window that takes files (the island's tray, the 时光 widget) is");
    RemovePropW(window,sillune::window_ids::FileDropProp);
    Expect(!OverProgram(inside),"and no longer once it stops taking them");
    SetPropW(window,sillune::window_ids::DesktopShelfProp,reinterpret_cast<HANDLE>(1));
    Expect(OverProgram(inside),"another organizer still is");
    RemovePropW(window,sillune::window_ids::DesktopShelfProp);
    DestroyWindow(window);
    std::cout<<"organizer drag target passed\n";
    return 0;
}
