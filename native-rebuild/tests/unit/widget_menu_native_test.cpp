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
    const auto selectOrganizer=[&](bool canDelete,bool canRemove,int rootRow,int childRow,UINT expected,
        sillune::organizer::CollectionCategory category=sillune::organizer::CollectionCategory::None,bool canType=true){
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
        const auto selected=SilluneWidgetMenu::ShowOrganizer(owner,{200,200},childRow%2==0,childRow>=2,true,false,canDelete,canRemove,
            {},category,canType);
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
    organizerMenus=selectOrganizer(false,false,3,-1,11,sillune::organizer::CollectionCategory::None,false)&&organizerMenus; // A desktop tab cannot set a type.
    organizerMenus=selectOrganizer(false,false,3,2,SilluneWidgetMenu::OrganizerTypeCommand+2)&&organizerMenus; // Document type.
    organizerMenus=selectOrganizer(false,false,3,0,SilluneWidgetMenu::OrganizerTypeCommand)&&organizerMenus; // 不设置 keeps it manual.
    organizerMenus=selectOrganizer(false,false,4,-1,11)&&organizerMenus; // Settings follows the type submenu without a selected icon.
    organizerMenus=selectOrganizer(false,false,5,-1,12)&&organizerMenus; // Lock follows settings when the icon submenu is absent.
    organizerMenus=selectOrganizer(false,false,6,-1,1)&&organizerMenus; // Close follows lock when the icon submenu is absent.
    organizerMenus=selectOrganizer(true,true,3,0,SilluneWidgetMenu::OrganizerRemoveIcon)&&organizerMenus;
    organizerMenus=selectOrganizer(true,true,3,1,SilluneWidgetMenu::OrganizerDeleteIcon)&&organizerMenus;
    organizerMenus=selectOrganizer(true,true,7,-1,1)&&organizerMenus; // Close follows lock directly.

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
    // The Windows desktop/icon submenu is built on the shell thread as soon as
    // the root menu opens. A private desktop has no Explorer to answer, so a
    // stand-in source supplies the rows and records the invoked command.
    bool shellMenus=true;
    {
        struct StandIn
        {
            HANDLE releaseBuild=CreateEventW(nullptr,true,false,nullptr);
            HANDLE buildCalled=CreateEventW(nullptr,true,false,nullptr);
            HANDLE buildReturned=CreateEventW(nullptr,true,false,nullptr);
            std::atomic<int> invoked{-1};
            std::atomic<DWORD> invokedThread{0};
            std::vector<std::wstring> rows;
            std::vector<SilluneWidgetMenu::OrganizerShellMenuNode> tree;
            bool waitForRelease=false;
            ~StandIn(){
                CloseHandle(releaseBuild);CloseHandle(buildCalled);CloseHandle(buildReturned);
            }
        } standIn;
        SilluneWidgetMenu::OrganizerShellMenuSource source;
        source.labels=[&standIn]{
            SetEvent(standIn.buildCalled);
            if(standIn.waitForRelease)WaitForSingleObject(standIn.releaseBuild,10000);
            SetEvent(standIn.buildReturned);
            return standIn.rows;
        };
        source.invoked=[&standIn](std::size_t index){
            standIn.invokedThread=GetCurrentThreadId();
            standIn.invoked=static_cast<int>(index);
        };
        SilluneWidgetMenu::SetOrganizerShellMenuSourceForTest(source);
        const auto waitInvoked=[&](int expected){
            const auto deadline=GetTickCount64()+5000;
            while(GetTickCount64()<deadline&&standIn.invoked.load()!=expected)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            return standIn.invoked.load()==expected;
        };
        const auto clientHeight=[](HWND window){
            RECT rect{};
            return GetWindowRect(window,&rect)?rect.bottom-rect.top:0;
        };
        const auto resetBuild=[&]{
            ResetEvent(standIn.releaseBuild);ResetEvent(standIn.buildCalled);
            ResetEvent(standIn.buildReturned);
        };

        // 1. The submenu opens while the build is still running: it shows a
        // disabled loading row, then fills in and takes the chosen command.
        standIn.rows={L"alpha",L"beta",L"gamma"};standIn.waitForRelease=true;resetBuild();
        std::atomic<bool> loadingRowPassive{false},filledInPlace{false};
        std::thread loadingDriver([&]{
            HWND root=waitForMenu(owner);
            if(!root)return;
            focusRow(root,0);
            PostMessageW(root,WM_KEYDOWN,VK_RIGHT,1);
            HWND child=waitForMenu(root);
            if(!child){PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);return;}
            const int loadingHeight=clientHeight(child);
            focusRow(child,0);
            PostMessageW(child,WM_KEYDOWN,VK_RETURN,1);
            loadingRowPassive=IsWindow(child)!=FALSE&&standIn.invoked.load()<0;
            SetEvent(standIn.releaseBuild);
            const auto deadline=GetTickCount64()+5000;
            while(GetTickCount64()<deadline&&clientHeight(child)<=loadingHeight)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            filledInPlace=clientHeight(child)>loadingHeight;
            if(filledInPlace){
                focusRow(child,2);
                PostMessageW(child,WM_KEYDOWN,VK_RETURN,1);
            }else PostMessageW(child,WM_KEYDOWN,VK_ESCAPE,1);
        });
        const UINT loadingResult=SilluneWidgetMenu::ShowOrganizer(owner,{200,200},false,false,true,false);
        loadingDriver.join();
        if(loadingResult!=0||!waitInvoked(2)||!loadingRowPassive||!filledInPlace||
            standIn.invokedThread.load()==GetCurrentThreadId()){
            std::cerr<<"FAIL shell submenu fills in after showing a loading row\n";shellMenus=false;
        }
        standIn.waitForRelease=false;

        // 2. A build that finished before the submenu opens shows its rows at
        // once, and the picked row runs on the shell thread.
        standIn.rows={L"one",L"two",L"three"};standIn.invoked=-1;resetBuild();
        std::atomic<bool> rowsReadyWhenOpened{false};
        std::thread readyDriver([&]{
            HWND root=waitForMenu(owner);
            if(!root)return;
            WaitForSingleObject(standIn.buildReturned,5000);
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            focusRow(root,0);
            PostMessageW(root,WM_KEYDOWN,VK_RIGHT,1);
            HWND child=waitForMenu(root);
            if(!child){PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);return;}
            const int dpi=static_cast<int>(GetDpiForWindow(child));
            rowsReadyWhenOpened=clientHeight(child)>2*MulDiv(32,dpi>0?dpi:96,96);
            focusRow(child,1);
            PostMessageW(child,WM_KEYDOWN,VK_RETURN,1);
        });
        const UINT readyResult=SilluneWidgetMenu::ShowOrganizer(owner,{200,200},false,false,true,false);
        readyDriver.join();
        if(readyResult!=0||!waitInvoked(1)||!rowsReadyWhenOpened){
            std::cerr<<"FAIL shell submenu built before opening shows its rows directly\n";shellMenus=false;
        }

        // 3. An empty build leaves a disabled row and an escapable menu.
        standIn.rows.clear();standIn.invoked=-1;resetBuild();
        std::thread missingDriver([&]{
            HWND root=waitForMenu(owner);
            if(!root)return;
            WaitForSingleObject(standIn.buildReturned,5000);
            focusRow(root,0);
            PostMessageW(root,WM_KEYDOWN,VK_RIGHT,1);
            HWND child=waitForMenu(root);
            if(!child){PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);return;}
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            focusRow(child,0);
            PostMessageW(child,WM_KEYDOWN,VK_RETURN,1);
            if(IsWindow(child))PostMessageW(child,WM_KEYDOWN,VK_ESCAPE,1);
            if(IsWindow(root))PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);
        });
        const UINT missingResult=SilluneWidgetMenu::ShowOrganizer(owner,{200,200},false,false,true,false);
        missingDriver.join();
        if(missingResult!=0||standIn.invoked.load()>=0){
            std::cerr<<"FAIL unavailable shell menu is not escapable\n";shellMenus=false;
        }

        // 4. Closing the organizer without opening the submenu abandons the
        // build instead of loading extensions for a menu nobody sees.
        standIn.rows={L"unused"};standIn.invoked=-1;standIn.waitForRelease=true;resetBuild();
        std::thread abandonDriver([&]{
            if(HWND root=waitForMenu(owner))PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);
        });
        const UINT abandonResult=SilluneWidgetMenu::ShowOrganizer(owner,{200,200},false,false,true,false);
        abandonDriver.join();
        if(WaitForSingleObject(standIn.buildCalled,200)==WAIT_OBJECT_0){
            SetEvent(standIn.releaseBuild);
            WaitForSingleObject(standIn.buildReturned,5000);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if(abandonResult!=0||standIn.invoked.load()>=0){
            std::cerr<<"FAIL closing the organizer abandons the shell build\n";shellMenus=false;
        }
        standIn.waitForRelease=false;

        // 5. Explorer's menu nests (查看, 新建, 发送到). A shell submenu window
        // must open the level below it by hover and by click, not only the
        // organizer root.
        standIn.tree={
            {L"folder",{{L"copy",{}},{L"paste",{}}}},
            {L"refresh",{}}
        };
        standIn.invoked=-1;resetBuild();
        source.labels=nullptr;
        source.tree=[&standIn]{return standIn.tree;};
        SilluneWidgetMenu::SetOrganizerShellMenuSourceForTest(source);
        std::atomic<bool> nestedHoverOpened{false},nestedClickOpened{false};
        std::thread nestedDriver([&]{
            HWND root=waitForMenu(owner);
            if(!root)return;
            WaitForSingleObject(standIn.buildReturned,5000);
            focusRow(root,0);
            PostMessageW(root,WM_KEYDOWN,VK_RIGHT,1);
            HWND child=waitForMenu(root);
            if(!child){PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);return;}
            // Wait until any loading row has been replaced by the real rows.
            const int dpi=static_cast<int>(GetDpiForWindow(child));
            const int rowHeight=MulDiv(32,dpi>0?dpi:96,96);
            const int padding=MulDiv(8,dpi>0?dpi:96,96);
            RECT bounds{};
            const auto fillDeadline=GetTickCount64()+5000;
            while(GetTickCount64()<fillDeadline){
                GetClientRect(child,&bounds);
                if(bounds.bottom>=2*padding+2*rowHeight)break;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            const POINT firstRow{bounds.right/2,padding+rowHeight/2};
            // Hover opens after the menu's own 180 ms delay.
            PostMessageW(child,WM_MOUSEMOVE,0,MAKELPARAM(firstRow.x,firstRow.y));
            HWND grandchild=waitForMenu(child);
            nestedHoverOpened=grandchild!=nullptr;
            if(grandchild){
                PostMessageW(grandchild,WM_KEYDOWN,VK_ESCAPE,1);
                const auto closeDeadline=GetTickCount64()+2000;
                while(IsWindow(grandchild)&&GetTickCount64()<closeDeadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            // A click on the same row opens it again.
            PostMessageW(child,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(firstRow.x,firstRow.y));
            PostMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(firstRow.x,firstRow.y));
            grandchild=waitForMenu(child);
            nestedClickOpened=grandchild!=nullptr;
            if(grandchild){
                focusRow(grandchild,0);
                PostMessageW(grandchild,WM_KEYDOWN,VK_RETURN,1);
            }else{
                if(IsWindow(child))PostMessageW(child,WM_KEYDOWN,VK_ESCAPE,1);
                if(IsWindow(root))PostMessageW(root,WM_KEYDOWN,VK_ESCAPE,1);
            }
        });
        const UINT nestedResult=SilluneWidgetMenu::ShowOrganizer(owner,{200,200},false,false,true,false);
        nestedDriver.join();
        if(nestedResult!=0||!nestedHoverOpened.load()||!nestedClickOpened.load()||
            !waitInvoked(0)||standIn.invokedThread.load()==GetCurrentThreadId()){
            std::cerr<<"FAIL nested shell submenu opens from its parent's rows (hover "
                <<nestedHoverOpened.load()<<", click "<<nestedClickOpened.load()<<")\n";
            shellMenus=false;
        }

        SilluneWidgetMenu::SetOrganizerShellMenuSourceForTest({});
    }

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
    if(!organizerMenus||!compactMenus||!shellMenus)return 1;
	std::cout << "PASS organizer display choices, deletion submenu, disabled delete and root menu order\n";
	std::cout << "PASS component context menus omit reset and retain their compact trailing actions\n";
	std::cout << "PASS shell menu lifecycle and nested submenus\n";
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
