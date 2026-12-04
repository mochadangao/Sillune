#include "platform/windows/widget_ui/SilluneWidgetMenu.h"
#include "platform/windows/widget_ui/desktop_level.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <iostream>
#include <string>
#include <thread>

namespace
{
struct Probe
{
	std::atomic<bool> found = false;
	std::atomic<bool> valid = true;
};

BOOL CALLBACK FindMenu(HWND window, LPARAM data)
{
	auto* probe = reinterpret_cast<Probe*>(data);
	wchar_t className[64]{};
	GetClassNameW(window, className, _countof(className));
	if (std::wcscmp(className, L"SilluneWidgetMenuWindow") != 0) return TRUE;

	RECT bounds{};
	if (!GetWindowRect(window, &bounds) ||
		bounds.right <= bounds.left || bounds.bottom <= bounds.top ||
		bounds.right - bounds.left < 170 || bounds.bottom - bounds.top < 40)
		probe->valid = false;
	else
		probe->found = true;

	PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 1);
	return FALSE;
}

void DriveEscape(Probe* probe)
{
	for (int attempt = 0; attempt < 5000 && !probe->found; ++attempt)
	{
		EnumWindows(FindMenu, reinterpret_cast<LPARAM>(probe));
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!probe->found) probe->valid = false;
}

HWND Owner()
{
	return CreateWindowExW(
		WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
		L"STATIC",
		L"menu-test",
		WS_POPUP,
		0, 0, 1, 1,
		nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}
}

int RunScenario()
{
	const HWND owner = Owner();
	if (!owner)
	{
		std::cerr << "FAIL owner creation\n";
		return 1;
	}

	Probe probe;
	std::thread driver(DriveEscape, &probe);
	const UINT result = SilluneWidgetMenu::ShowActions(
		owner, POINT{ 32000, 32000 }, true, true, false, false,
		false, true, false, true, false);
	driver.join();

	if (result != 0 || !probe.found || !probe.valid)
	{
		std::cerr << "FAIL custom popup menu smoke\n";
		return 1;
	}
    struct ChildProbe {HWND owner=nullptr,menu=nullptr;};
    const auto findOwned=[](HWND parent){
        ChildProbe menuProbe;menuProbe.owner=parent;
        EnumWindows([](HWND hwnd,LPARAM data)->BOOL{
            auto& current=*reinterpret_cast<ChildProbe*>(data);wchar_t name[64]{};GetClassNameW(hwnd,name,64);
            if(std::wcscmp(name,L"SilluneWidgetMenuWindow")==0&&GetWindow(hwnd,GW_OWNER)==current.owner){current.menu=hwnd;return FALSE;}
            return TRUE;
        },reinterpret_cast<LPARAM>(&menuProbe));
        return menuProbe.menu;
    };
    const auto waitForMenu=[&](HWND parent){
        const auto deadline=GetTickCount64()+3000;
        while(GetTickCount64()<deadline){
            if(HWND window=findOwned(parent))return window;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return static_cast<HWND>(nullptr);
    };
    const auto focusRow=[](HWND window,int row){
        PostMessageW(window,WM_KEYDOWN,VK_HOME,1);
        for(int i=0;i<row;++i)PostMessageW(window,WM_KEYDOWN,VK_DOWN,1);
    };
    const auto selectOrganizer=[&](bool canDelete,bool canRemove,int rootRow,int childRow,UINT expected){
        std::thread menuDriver([&]{
            HWND root=waitForMenu(owner);
            if(!root)return;
            focusRow(root,rootRow);
            HWND target=root;
            if(childRow>=0){
                PostMessageW(root,WM_KEYDOWN,VK_RIGHT,1);
                target=waitForMenu(root);
                if(!target){PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);return;}
                focusRow(target,childRow);
            }
            PostMessageW(target,WM_KEYDOWN,VK_RETURN,1);
            // If a direct row unexpectedly opens a submenu, end the failed case.
            const auto deadline=GetTickCount64()+2000;
            while(IsWindow(root)&&GetTickCount64()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if(HWND child=findOwned(root))PostMessageW(child,WM_KEYDOWN,VK_ESCAPE,1);
            if(IsWindow(root))PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);
        });
        const auto selected=SilluneWidgetMenu::ShowOrganizer(owner,{200,200},childRow%2==0,childRow>=2,true,false,canDelete,canRemove);
        menuDriver.join();
        if(selected==expected)return true;
        std::cerr<<"FAIL organizer menu row "<<rootRow<<", child "<<childRow<<": expected "<<expected<<", got "<<selected<<'\n';
        return false;
    };
    bool organizerMenus=true;
    for(int option=0;option<4;++option)
        organizerMenus=selectOrganizer(false,false,0,option,static_cast<UINT>(4+option))&&organizerMenus;
    organizerMenus=selectOrganizer(true,false,3,0,SilluneWidgetMenu::OrganizerDeleteIcon)&&organizerMenus; // Delete is reachable without a removable selection.
    organizerMenus=selectOrganizer(true,true,3,0,SilluneWidgetMenu::OrganizerRemoveIcon)&&organizerMenus;
    organizerMenus=selectOrganizer(true,true,3,1,SilluneWidgetMenu::OrganizerDeleteIcon)&&organizerMenus;
    organizerMenus=selectOrganizer(false,true,3,1,SilluneWidgetMenu::OrganizerRemoveIcon)&&organizerMenus; // Disabled delete is skipped.
    organizerMenus=selectOrganizer(false,false,3,-1,11)&&organizerMenus; // Without a selected icon settings follows the material submenu directly.
    organizerMenus=selectOrganizer(false,false,4,-1,12)&&organizerMenus; // Lock follows settings when the icon submenu is absent.
    organizerMenus=selectOrganizer(false,false,5,-1,1)&&organizerMenus; // Close follows lock when the icon submenu is absent.
    organizerMenus=selectOrganizer(true,true,3,0,SilluneWidgetMenu::OrganizerRemoveIcon)&&organizerMenus;
    organizerMenus=selectOrganizer(true,true,3,1,SilluneWidgetMenu::OrganizerDeleteIcon)&&organizerMenus;
    organizerMenus=selectOrganizer(true,true,6,-1,1)&&organizerMenus; // Close follows lock directly.

    const auto selectBeforeClose=[&](const char* label,const std::function<UINT()>& show,UINT expected){
        std::atomic<UINT> selected{0};
        std::thread menuDriver([&]{
            HWND root=waitForMenu(owner);
            if(!root)return;
            PostMessageW(root,WM_KEYDOWN,VK_END,1);
            PostMessageW(root,WM_KEYDOWN,VK_UP,1);
            PostMessageW(root,WM_KEYDOWN,VK_RETURN,1);
            const auto deadline=GetTickCount64()+2000;
            while(IsWindow(root)&&GetTickCount64()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if(HWND child=findOwned(root))PostMessageW(child,WM_KEYDOWN,VK_ESCAPE,1);
            if(IsWindow(root))PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);
        });
        selected=show();
        menuDriver.join();
        if(selected==expected)return true;
        std::cerr<<"FAIL "<<label<<" menu before-close row: expected "<<expected<<", got "<<selected<<'\n';
        return false;
    };
    bool compactMenus=true;
    for(int theme=0;theme<4;++theme){
        std::thread menuDriver([&]{
            if(HWND root=waitForMenu(owner)){
                focusRow(root,2);
                PostMessageW(root,WM_KEYDOWN,VK_RETURN,1);
            }
        });
        const auto selected=SilluneWidgetMenu::ShowActions(owner,{200,200},false,false,false,false,false,true,false,true,theme,true);
        menuDriver.join();
        if(selected!=11){std::cerr<<"FAIL calendar settings must follow theme and material without color rows\n";compactMenus=false;}
    }
    {
        std::thread menuDriver([&]{
            if(HWND root=waitForMenu(owner)){
                focusRow(root,0);PostMessageW(root,WM_KEYDOWN,VK_RIGHT,1);
                if(HWND child=waitForMenu(root)){
                    focusRow(child,3);PostMessageW(child,WM_KEYDOWN,VK_RETURN,1);
                }else PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);
            }
        });
        const auto selected=SilluneWidgetMenu::ShowActions(owner,{200,200},false,false,false,false,false,true,false,true,0,true);
        menuDriver.join();
        if(selected!=16){std::cerr<<"FAIL island calendar theme command\n";compactMenus=false;}
    }
    compactMenus=selectBeforeClose("widget actions",[&]{return SilluneWidgetMenu::ShowActions(owner,{200,200},false,false,false,false,false,false,false,false,0,false);},12)&&compactMenus;
    compactMenus=selectBeforeClose("spectrum",[&]{return SilluneWidgetMenu::ShowSpectrum(owner,{200,200},0,100,false,0,0);},12)&&compactMenus;
    compactMenus=selectBeforeClose("radial",[&]{return SilluneWidgetMenu::ShowRadial(owner,{200,200},false);},11)&&compactMenus;
    compactMenus=selectBeforeClose("notes",[&]{return SilluneWidgetMenu::ShowNotes(owner,{200,200},false,false);},12)&&compactMenus;
    compactMenus=selectBeforeClose("today todo",[&]{return SilluneWidgetMenu::ShowTodayTodo(owner,{200,200},false,true,true,false,false,false);},12)&&compactMenus;
    // Issue #16: a menu opened from a desktop widget must not become the
    // foreground window. Destroying a foreground menu can hand the foreground
    // to an application while Explorer still has the desktop host raised.
    {
        using namespace sillune::platform::windows;
        // SHELLDLL_DefView belongs to Explorer's process; register the class
        // locally so the fixture can create the same desktop child window.
        WNDCLASSW viewClass{};
        viewClass.hInstance=GetModuleHandleW(nullptr);
        viewClass.lpfnWndProc=DefWindowProcW;
        viewClass.lpszClassName=L"SHELLDLL_DefView";
        RegisterClassW(&viewClass);
        HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"STATIC",L"menu-desktop-host",
            WS_POPUP|WS_VISIBLE,0,0,800,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        HWND view=host?CreateWindowExW(0,L"SHELLDLL_DefView",L"",WS_CHILD|WS_VISIBLE,
            0,0,1,1,host,nullptr,GetModuleHandleW(nullptr),nullptr):nullptr;
        HWND desktopOwner=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"menu-desktop-owner",
            WS_POPUP|WS_VISIBLE,20,20,220,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!host||!view||!desktopOwner||!window_layer::Register(desktopOwner,window_layer::Kind::Desktop)){
            std::cerr<<"FAIL desktop menu fixture\n";
            return 1;
        }
        HWND desktopHost=desktop_level::Host();
        if(!desktopHost)desktopHost=host;
        desktop_level::foregroundDesktop=desktopHost;
        std::atomic<bool> passive{false};
        std::thread desktopMenuDriver([&]{
            const auto deadline=GetTickCount64()+3000;
            HWND menu=nullptr;
            while(GetTickCount64()<deadline&&!(menu=findOwned(desktopOwner)))
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if(menu){
                passive=(GetWindowLongPtrW(menu,GWL_EXSTYLE)&WS_EX_NOACTIVATE)!=0&&
                    GetForegroundWindow()!=menu;
                PostMessageW(menu,WM_KEYDOWN,VK_ESCAPE,1);
            }
        });
        const UINT desktopMenuResult=SilluneWidgetMenu::ShowOrganizer(desktopOwner,{200,200},false,false,true,false,true,true);
        desktopMenuDriver.join();
        const bool ok=desktopMenuResult==0&&passive;
        desktop_level::foregroundDesktop=nullptr;
        DestroyWindow(desktopOwner);
        if(view)DestroyWindow(view);
        if(host)DestroyWindow(host);
        if(!ok){
            std::cerr<<"FAIL organizer menu keeps desktop activation\n";
            return 1;
        }
    }
    DestroyWindow(owner);
    if(!organizerMenus||!compactMenus)return 1;
	std::cout << "PASS organizer display choices, deletion submenu, disabled delete and root menu order\n";
	std::cout << "PASS component context menus omit reset and retain their compact trailing actions\n";
	return 0;
}

int main(int argc, char** argv)
{
	if (argc > 1 && std::string(argv[1]) == "--scenario") return RunScenario();

	// Keyboard-driven cases need a desktop where no other window can take
	// activation and close a menu through WM_ACTIVATEAPP. Launch the scenario
	// on a private desktop; threads created by that process share it. When the
	// session forbids a private desktop, keep the interactive-desktop behavior.
	const auto name = L"SilluneWidgetMenuTest-" + std::to_wstring(GetCurrentProcessId());
	const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
	if (!desktop) return RunScenario();

	wchar_t executable[32768]{};
	GetModuleFileNameW(nullptr, executable, _countof(executable));
	const auto command = L"\"" + std::wstring(executable) + L"\" --scenario";
	const auto location = L"WinSta0\\" + name;
	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	startup.lpDesktop = const_cast<wchar_t*>(location.c_str());
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
	startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
	const HANDLE job = CreateJobObjectW(nullptr, nullptr);
	if (job)
	{
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
	}
	PROCESS_INFORMATION child{};
	const BOOL started = CreateProcessW(executable, const_cast<wchar_t*>(command.c_str()),
		nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child);
	if (!started)
	{
		if (job) CloseHandle(job);
		CloseDesktop(desktop);
		return RunScenario();
	}
	if (job) AssignProcessToJobObject(job, child.hProcess);
	WaitForSingleObject(child.hProcess, 30000);
	DWORD exitCode = 1;
	GetExitCodeProcess(child.hProcess, &exitCode);
	CloseHandle(child.hThread);
	CloseHandle(child.hProcess);
	if (job) CloseHandle(job);
	CloseDesktop(desktop);
	return static_cast<int>(exitCode);
}
