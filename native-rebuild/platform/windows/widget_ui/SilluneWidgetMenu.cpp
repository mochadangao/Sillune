#include "StdAfx.h"
#include "platform/windows/widget_ui/window_layer_policy.h"
#include "platform/windows/widget_ui/desktop_level.h"
#include "platform/windows/sillune_window_ids.h"
#include "SilluneWidgetMenu.h"
#include "core/dock/dock_model.h"
#include "platform/windows/widget_ui/direct_write_text.h"
#include "platform/windows/widget_ui/icon_art.h"
#include "platform/windows/widget_ui/windows_theme.h"
#include "platform/windows/widget_ui/ShellMenuThread.h"

#include "resource.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr const wchar_t* kWindowClass = sillune::window_ids::WidgetMenuClass;
constexpr int kRootWidth = 250;
constexpr int kSubmenuWidth = 170;
// The organizer deletion submenu carries full sentences ("从收纳盒移除
// （保留文件）"), which need more room than a generic action submenu.
constexpr int kOrganizerDeletionWidth = 260;
// Explorer's desktop commands carry long labels ("在此处打开 Powershell
// 窗口"); reserve the same range for their command IDs, clear of Sillune's.
constexpr int kShellMenuWidth = 300;
constexpr UINT kShellCommandFirst = 0x8000;
constexpr UINT kShellCommandLast = 0x8FFF;
constexpr unsigned kShellMenuMaxDepth = 4;
constexpr int kShellMenuLabelLength = 512;
constexpr int kRootRowHeight = 42;
constexpr int kSubmenuRowHeight = 32;
constexpr int kPadding = 8;
constexpr UINT kSubmenuCloseTimer = 2;
constexpr UINT kParentHoverTimer = 3;
// Shell submenu waiting for its rows; the shell thread sets no window message,
// so the popup polls its request while the placeholder is on screen.
constexpr UINT kShellMenuPollTimer = 4;
constexpr UINT kShellMenuPollMs = 40;
constexpr UINT kSubmenuCloseDelayMs = 3000;
constexpr int kSubmenuOverlap = 10;
constexpr int kSubmenuKeepAlivePadding = 48;

enum class MenuKind
{
	Root,
	Size,
	Position,
	Material,
	CalendarTheme,
	OrganizerDisplay,
	OrganizerDeletion,
	OrganizerType,
	DockSystemIcons,
	TimeStyle,
	SpectrumStyle,
	WeatherStyle,
	PerformanceStyle,
	PanelStyle,
	// Explorer's desktop menu mirrored into this menu: its children come from
	// IContextMenu and carry shell command ids, not Sillune commands.
	ShellDesktop
};

enum class MenuIcon
{
	None,
	Size,
	Position,
	Color,
	Lock,
	Close,
	Center,
	Refresh,
	Create,
	Material,
	Settings,
	Reset,
	Pin
};

// Shell-extension menus expose their icons as menu bitmaps, not HICONs; keep
// the copied bitmap alive for as long as the menu draws it. The GDI+ view is
// made when painting, not here: these bitmaps are copied on the shell thread,
// and GDI+ objects must be created and destroyed on the thread that draws.
struct ShellIcon
{
	HBITMAP handle = nullptr;
	~ShellIcon() { if (handle) DeleteObject(handle); }
};

struct MenuItem
{
	std::wstring label;
	UINT command = 0;
	MenuKind submenu = MenuKind::Root;
	MenuIcon icon = MenuIcon::None;
	bool separator = false;
	bool checked = false;
	bool enabled = true;
	std::vector<MenuItem> children{};
	std::shared_ptr<ShellIcon> shellIcon{};
};

// Explorer's desktop menu is the authoritative source for view, sort,
// refresh, new and third-party shell commands. This mirrors its HMENU into
// this menu so the organizer keeps its own appearance and passive activation;
// the IContextMenu must stay alive until the selected command is invoked.
struct DesktopShellMenu
{
	Microsoft::WRL::ComPtr<IShellView> view;
	// Item menus are resolved from these shell items; keeping the array also
	// keeps the selected paths alive while the context menu is open.
	Microsoft::WRL::ComPtr<IShellItemArray> selection;
	Microsoft::WRL::ComPtr<IContextMenu> context;
	std::vector<MenuItem> items;
	bool itemMenu = false;
};

enum class ShellMenuStatus
{
	Building,
	Ready,
	// Building finished without a usable menu (no Explorer, an empty result).
	Unavailable,
	// The UI thread took the items; the IContextMenu is still here for invoke.
	Taken
};

// One Explorer menu per organizer open. It is built on the shell thread as
// soon as the root menu is on screen, so opening the submenu finds the rows
// already there. The IContextMenu belongs to that thread's apartment, so the
// selected command is invoked there as well; the UI thread only ever reads the
// items through lock.
struct ShellMenuRequest
{
	HWND owner = nullptr;
	std::vector<std::wstring> paths;
	SilluneWidgetMenu::OrganizerShellMenuSource source;
	std::mutex lock;
	std::vector<MenuItem> items;
	ShellMenuStatus status = ShellMenuStatus::Building;
	DesktopShellMenu menu;
	// Set by the UI thread when the organizer closes. A build that has not
	// started yet then skips its work instead of loading shell extensions for
	// a menu nobody will see.
	std::atomic<bool> abandoned{ false };
};

struct OrganizerMenuOptions {
	bool collapsed = false;
	bool list = false;
	bool canDelete = false;
	bool canRemove = false;
	sillune::organizer::CollectionCategory category = sillune::organizer::CollectionCategory::None;
	bool canType = true;
	// Built by the shell thread while the root menu is open; ShowOrganizer
	// keeps the request alive until the selected command returns.
	std::shared_ptr<ShellMenuRequest> shellMenu;
};

struct MenuState
{
	HWND window = nullptr;
	HWND owner = nullptr;
	MenuKind kind = MenuKind::Root;
	SilluneWidgetMenu::Scope scope = SilluneWidgetMenu::Scope::Desktop;
	std::vector<MenuItem> items;
	int hover = -1;
	int pressed = -1;
	int scrollOffset = 0;
	int visibleRows = 0;
	int rowHeight = kRootRowHeight;
	int width = kRootWidth;
	int height = 0;
	double scale = 1.0;
	UINT result = 0;
	bool done = false;
	bool keepOwnerFocus = false;
	// Desktop menus keep the activation on their desktop owner instead of
	// taking the foreground themselves. Destroying a foreground menu can hand
	// the foreground to an unrelated application while Explorer still has the
	// desktop host raised; that transient would drop every desktop component
	// behind the host (issue #16).
	bool keepDesktopFocus = false;
	// Foreground at the moment the popup was opened. The passive popup never
	// activates, so a later change away from this window ends the desktop
	// interaction even if WM_ACTIVATEAPP is not delivered.
	HWND foregroundAtOpen = nullptr;
	bool compact = false;
	int x = 0;
	int y = 0;
	int scalePercent = 100;
	bool locked = false;
	bool frosted = false;
	int calendarTheme = 0;
	int timeStyle = 0;
	// The time widget's material (0 none, 1 liquid, 2 frosted); -1 elsewhere.
	int clockMaterial = -1;
	OrganizerMenuOptions organizer;
	bool childOpen = false;
	bool parentHoverArmed = false;
	// This shell submenu is showing its placeholder until the build lands.
	bool waitingForShellMenu = false;
};

int Scale(const MenuState* state, int value)
{
	return static_cast<int>(std::lround(value * state->scale));
}

void AddRootItems(MenuState* state)
{
	state->items =
	{
		{ L"新建时间", SilluneWidgetMenu::CreateCommand, MenuKind::Root, MenuIcon::Create },
		{ L"\u65f6\u95f4\u6837\u5f0f", 0, MenuKind::TimeStyle, MenuIcon::Color },
		{ L"材质设置", 0, MenuKind::Material, MenuIcon::Material },
		// 大小, 位置 and 组件颜色 are on the settings page.
		{ L"", 0, MenuKind::Root, MenuIcon::None, true },
		{ L"\u6253\u5f00\u8bbe\u7f6e", 11,
			MenuKind::Root, MenuIcon::Settings },
		{ L"\u9501\u5b9a\u4f4d\u7f6e", IDM_SILLUNE_WIDGET_LOCK,
			MenuKind::Root, MenuIcon::Lock, false, state->locked },
		{ L"", 0, MenuKind::Root, MenuIcon::None, true },
		{ L"\u5173\u95ed\u7ec4\u4ef6", IDM_CLOSESKIN,
			MenuKind::Root, MenuIcon::Close }
	};
}

void AddSizeItems(MenuState* state)
{
	for (int percent = 50; percent <= 300; percent += 10)
	{
		WCHAR label[16];
		_snwprintf_s(label, _TRUNCATE, L"%i%%", percent);
		state->items.push_back(
		{
			label,
			static_cast<UINT>(IDM_SILLUNE_WIDGET_SIZE_FIRST + (percent - 50) / 10),
			MenuKind::Size,
			MenuIcon::None,
			false,
			percent == state->scalePercent
		});
	}
}

void AddPositionItems(MenuState* state)
{
	WCHAR xLabel[32];
	WCHAR yLabel[32];
	_snwprintf_s(xLabel, _TRUNCATE, L"X: %i", state->x);
	_snwprintf_s(yLabel, _TRUNCATE, L"Y: %i", state->y);
	state->items =
	{
		{ xLabel, IDM_SILLUNE_WIDGET_POSITION, MenuKind::Position },
		{ yLabel, IDM_SILLUNE_WIDGET_POSITION, MenuKind::Position },
		{ L"", 0, MenuKind::Position, MenuIcon::None, true },
		{ L"\u5c45\u4e2d", IDM_SILLUNE_WIDGET_CENTER,
			MenuKind::Position, MenuIcon::Center },
		{ L"\u6c34\u5e73\u5c45\u4e2d", IDM_SILLUNE_WIDGET_CENTER_HORIZONTAL,
			MenuKind::Position, MenuIcon::Center }
	};
}

// The Dock's material submenu also offers "none"; it carries its state in
// timeStyle, which the material submenu does not otherwise use.
constexpr int kDockMaterialGlass = -1, kDockMaterialNone = -2;
constexpr UINT kMaterialNoneCommand = 7;
// The calendar adds an opaque "普通" choice.
constexpr int kCalendarMaterialGlass = -3, kCalendarMaterialSolid = -4;
constexpr UINT kMaterialSolidCommand = 20;

void AddMaterialItems(MenuState* state)
{
	const bool dock = state->timeStyle == kDockMaterialGlass || state->timeStyle == kDockMaterialNone;
	const bool none = state->timeStyle == kDockMaterialNone;
	const bool calendar = state->timeStyle == kCalendarMaterialGlass || state->timeStyle == kCalendarMaterialSolid;
	const bool solid = state->timeStyle == kCalendarMaterialSolid;
	state->items.clear();
	if (state->clockMaterial >= 0)
	{
		// The card clocks (style 7 and up) always sit on a material.
		if (state->timeStyle < 7) state->items.push_back({ L"无材质", kMaterialNoneCommand, MenuKind::Material, MenuIcon::None, false, state->clockMaterial == 0 });
		state->items.push_back({ L"液态玻璃", 8, MenuKind::Material, MenuIcon::None, false, state->clockMaterial == 1 });
		state->items.push_back({ L"磨砂玻璃", 9, MenuKind::Material, MenuIcon::None, false, state->clockMaterial == 2 });
		return;
	}
	if (calendar) state->items.push_back({ L"\u666e\u901a", kMaterialSolidCommand, MenuKind::Material, MenuIcon::None, false, solid });
	state->items.push_back({ L"\u6db2\u6001\u73bb\u7483", 8, MenuKind::Material, MenuIcon::None, false, !none && !solid && !state->frosted });
	state->items.push_back({ L"\u78e8\u7802\u73bb\u7483", 9, MenuKind::Material, MenuIcon::None, false, !none && !solid && state->frosted });
	if (dock) state->items.push_back({ L"\u65e0", kMaterialNoneCommand, MenuKind::Material, MenuIcon::None, false, none });
}

bool IsShellCommand(UINT command)
{
	return command >= kShellCommandFirst && command <= kShellCommandLast;
}

bool HasDesktopShellMenu()
{
	// Explorer can keep the icon view in Progman or in a WorkerW. GetShellWindow
	// only returns Progman, so checking it alone hides the menu on desktops whose
	// icons moved to WorkerW (common on Windows 11 after desktop layout changes).
	// Host() already enumerates both classes; reuse the same host the widgets use.
	const HWND host = sillune::platform::windows::desktop_level::Host();
	// The organizer menu is also exercised on private test desktops, where
	// there is no Explorer host to supply a desktop menu.
	return host && sillune::platform::windows::desktop_level::HostsDesktopIcons(host);
}

// Installed only by the menu tests, which have no Explorer to answer. Guarded
// because the build task reads it on the shell thread.
std::mutex organizerShellMenuSourceLock;
SilluneWidgetMenu::OrganizerShellMenuSource organizerShellMenuSource;

SilluneWidgetMenu::OrganizerShellMenuSource OrganizerShellMenuSourceCopy()
{
	std::lock_guard lock(organizerShellMenuSourceLock);
	return organizerShellMenuSource;
}

std::wstring ShellLabel(const wchar_t* raw)
{
	std::wstring label;
	for (const wchar_t* p = raw; p && *p; ++p)
	{
		if (*p == L'\t') break;
		if (*p == L'&')
		{
			if (p[1] == L'&') { label.push_back(L'&'); ++p; }
			continue;
		}
		label.push_back(*p);
	}
	while (!label.empty() && label.back() == L' ') label.pop_back();
	return label;
}

// Windows labels carry the keyboard accelerator in parentheses ("查看(&V)").
// This menu has no key navigation, so drop the accelerator while keeping real
// parentheses and a trailing ellipsis.
std::wstring StripAccelerator(std::wstring label)
{
	std::size_t suffix = 0;
	if (label.size() >= 3 && label.compare(label.size() - 3, 3, L"...") == 0)
		suffix = 3;
	else if (!label.empty() && label.back() == L'…')
		suffix = 1;
	const std::size_t end = label.size() - suffix;
	if (end < 3 || label[end - 1] != L')') return label;
	const std::size_t open = label.rfind(L'(', end - 1);
	if (open == std::wstring::npos) return label;
	const std::size_t inner = end - open - 2;
	if (inner < 1 || inner > 2) return label;
	for (std::size_t index = open + 1; index < end - 1; ++index)
	{
		const wchar_t character = label[index];
		if (!((character >= L'0' && character <= L'9') ||
			(character >= L'A' && character <= L'Z') ||
			(character >= L'a' && character <= L'z'))) return label;
	}
	label.erase(open, end - open);
	while (!label.empty() && label.back() == L' ') label.pop_back();
	return label;
}

std::shared_ptr<ShellIcon> ReadShellIcon(HMENU menu, int index)
{
	MENUITEMINFOW info{};
	info.cbSize = sizeof(info);
	info.fMask = MIIM_BITMAP;
	if (!GetMenuItemInfoW(menu, index, TRUE, &info) || !info.hbmpItem) return nullptr;
	const auto marker = reinterpret_cast<INT_PTR>(info.hbmpItem);
	// HBMMENU_CALLBACK (-1) and the HBMMENU_* values (1..6) are sentinels,
	// not bitmap handles.
	if (marker == -1 || (marker >= 1 && marker <= 6)) return nullptr;
	// LR_CREATEDIBSECTION keeps the pixels readable from the drawing thread.
	HBITMAP copy = static_cast<HBITMAP>(
		CopyImage(info.hbmpItem, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
	if (!copy) return nullptr;
	auto icon = std::make_shared<ShellIcon>();
	icon->handle = copy;
	return icon;
}

void ConvertShellMenu(HMENU menu, std::vector<MenuItem>& items, unsigned depth)
{
	if (!menu || depth > kShellMenuMaxDepth) return;
	for (int index = 0, count = GetMenuItemCount(menu); index < count; ++index)
	{
		// Explorer's view submenus (查看, 分组依据) and shell-extension submenus
		// (TortoiseSVN) report MF_SEPARATOR in GetMenuState even though they own a
		// popup; a real separator never has a child menu, so the submenu wins.
		HMENU child = GetSubMenu(menu, index);
		const UINT state = GetMenuState(menu, index, MF_BYPOSITION);
		if (state == static_cast<UINT>(-1)) continue;
		if ((state & MF_SEPARATOR) && !child)
		{
			if (!items.empty() && !items.back().separator)
				items.push_back({ L"", 0, MenuKind::Root, MenuIcon::None, true });
			continue;
		}
		wchar_t raw[kShellMenuLabelLength]{};
		GetMenuStringW(menu, index, raw, _countof(raw), MF_BYPOSITION);
		std::wstring label = StripAccelerator(ShellLabel(raw));
		if (label.empty() && !child) continue;
		MenuItem item;
		item.label = std::move(label);
		item.enabled = !(state & (MF_DISABLED | MF_GRAYED));
		item.checked = (state & MF_CHECKED) != 0;
		item.shellIcon = ReadShellIcon(menu, index);
		if (child)
		{
			item.submenu = MenuKind::ShellDesktop;
			ConvertShellMenu(child, item.children, depth + 1);
			if (item.children.empty()) continue;
		}
		else
		{
			// Explorer reserves this range in QueryContextMenu; ids outside it
			// belong to a menu item we cannot invoke through this context.
			const UINT command = GetMenuItemID(menu, index);
			if (!IsShellCommand(command)) continue;
			item.command = command;
		}
		items.push_back(std::move(item));
	}
}

bool QueryShellMenu(DesktopShellMenu& result)
{
	if (!result.context) return false;
	HMENU menu = CreatePopupMenu();
	if (!menu) return false;
	const HRESULT added = result.context->QueryContextMenu(menu, 0,
		kShellCommandFirst, kShellCommandLast, CMF_NORMAL | CMF_EXTENDEDVERBS);
	if (SUCCEEDED(added)) ConvertShellMenu(menu, result.items, 0);
	DestroyMenu(menu);
	while (!result.items.empty() && result.items.back().separator) result.items.pop_back();
	while (!result.items.empty() && result.items.front().separator) result.items.erase(result.items.begin());
	return SUCCEEDED(added) && !result.items.empty();
}

bool BuildBackgroundShellMenu(HWND owner, DesktopShellMenu& result)
{
	Microsoft::WRL::ComPtr<IShellFolder> folder;
	if (FAILED(SHGetDesktopFolder(folder.GetAddressOf())) || !folder) return false;
	if (FAILED(folder->CreateViewObject(owner, IID_IShellView,
			reinterpret_cast<void**>(result.view.GetAddressOf()))) || !result.view) return false;
	if (FAILED(result.view->GetItemObject(SVGIO_BACKGROUND, IID_IContextMenu,
			reinterpret_cast<void**>(result.context.GetAddressOf()))) || !result.context) return false;
	return QueryShellMenu(result);
}

bool BuildItemShellMenu(const std::vector<std::wstring>& paths, DesktopShellMenu& result)
{
	// PIDLs are allocated by the shell and must be freed even if a later path
	// fails to parse.
	struct Pidls
	{
		std::vector<PIDLIST_ABSOLUTE> values;
		std::vector<PCIDLIST_ABSOLUTE> pointers;
		~Pidls() { for (PIDLIST_ABSOLUTE pidl : values) CoTaskMemFree(pidl); }
	} pidls;
	pidls.values.reserve(paths.size());
	pidls.pointers.reserve(paths.size());
	for (const std::wstring& path : paths)
	{
		PIDLIST_ABSOLUTE pidl = nullptr;
		if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr)) || !pidl)
			return false;
		pidls.values.push_back(pidl);
		pidls.pointers.push_back(pidl);
	}
	if (pidls.pointers.empty()) return false;
	if (FAILED(SHCreateShellItemArrayFromIDLists(
			static_cast<UINT>(pidls.pointers.size()), pidls.pointers.data(),
			result.selection.GetAddressOf())) || !result.selection) return false;
	if (FAILED(result.selection->BindToHandler(nullptr, BHID_SFUIObject,
			IID_IContextMenu, reinterpret_cast<void**>(result.context.GetAddressOf()))) ||
		!result.context) return false;
	return QueryShellMenu(result);
}

void BuildDesktopShellMenu(HWND owner, const std::vector<std::wstring>& selectedPaths,
	DesktopShellMenu& result)
{
	result = DesktopShellMenu{};
	if (!HasDesktopShellMenu()) return;
	if (!selectedPaths.empty() && BuildItemShellMenu(selectedPaths, result))
	{
		result.itemMenu = true;
		return;
	}
	// A selection that no longer resolves (deleted between click and menu)
	// falls back to the desktop menu instead of showing an empty submenu.
	result = DesktopShellMenu{};
	BuildBackgroundShellMenu(owner, result);
}

void InvokeShellMenuCommand(IContextMenu* context, HWND owner, POINT position, UINT command)
{
	if (!context || !IsShellCommand(command)) return;
	CMINVOKECOMMANDINFOEX info{};
	info.cbSize = sizeof(info);
	info.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE;
	info.hwnd = owner;
	info.lpVerb = MAKEINTRESOURCEA(command - kShellCommandFirst);
	info.lpVerbW = MAKEINTRESOURCEW(command - kShellCommandFirst);
	info.nShow = SW_SHOWNORMAL;
	info.ptInvoke = position;
	context->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&info));
}

// The rows shown while the shell thread is still building the menu, and when
// it comes back with nothing usable.
MenuItem ShellMenuPlaceholder(const wchar_t* label)
{
	return MenuItem{ label, 0, MenuKind::Root, MenuIcon::None, false, false, false };
}

// The test seam's nested rows take Explorer's shape: an item with children is
// a submenu, and leaves get consecutive ids from the shell command range, so
// the menu window and the invoke path cannot tell them from a real menu.
void AddStandInRows(const std::vector<SilluneWidgetMenu::OrganizerShellMenuNode>& nodes,
	std::vector<MenuItem>& items, unsigned& nextCommand)
{
	for (const SilluneWidgetMenu::OrganizerShellMenuNode& node : nodes)
	{
		MenuItem item;
		item.label = node.label;
		if (node.children.empty())
		{
			item.command = kShellCommandFirst + nextCommand++;
		}
		else
		{
			item.submenu = MenuKind::ShellDesktop;
			AddStandInRows(node.children, item.children, nextCommand);
		}
		items.push_back(std::move(item));
	}
}

// Builds one request on the shell thread. The tests replace Explorer with a
// label source; everything else here is the production path.
bool PostShellMenuBuild(const std::shared_ptr<ShellMenuRequest>& request)
{
	return sillune::platform::windows::ShellMenuThread::Post([request] {
		if (request->abandoned) return;
		DesktopShellMenu built;
		std::vector<MenuItem> items;
		if (request->source.tree)
		{
			unsigned nextCommand = 0;
			AddStandInRows(request->source.tree(), items, nextCommand);
		}
		else if (request->source.labels)
		{
			const std::vector<std::wstring> labels = request->source.labels();
			for (std::size_t index = 0; index < labels.size(); ++index)
				items.push_back({ labels[index], kShellCommandFirst + static_cast<UINT>(index),
					MenuKind::Root, MenuIcon::None, false, false, true });
		}
		else
		{
			BuildDesktopShellMenu(request->owner, request->paths, built);
			items = std::move(built.items);
		}
		std::lock_guard lock(request->lock);
		// The organizer already closed while extensions were loading: drop the
		// result here, on the thread that owns it, rather than handing it back.
		if (request->abandoned) return;
		request->items = std::move(items);
		request->menu = std::move(built);
		request->status = request->items.empty() ? ShellMenuStatus::Unavailable : ShellMenuStatus::Ready;
	});
}

void StartShellMenuBuild(const std::shared_ptr<ShellMenuRequest>& request)
{
	if (PostShellMenuBuild(request)) return;
	std::lock_guard lock(request->lock);
	request->status = ShellMenuStatus::Unavailable;
}

enum class ShellMenuTake
{
	// Still building; the submenu keeps showing its placeholder.
	Waiting,
	Ready,
	// No menu will arrive, or it already went to another menu window.
	Unusable
};

ShellMenuTake TakeShellMenuItems(ShellMenuRequest& request, std::vector<MenuItem>& items)
{
	std::lock_guard lock(request.lock);
	if (request.status == ShellMenuStatus::Ready)
	{
		items = std::move(request.items);
		request.status = ShellMenuStatus::Taken;
		return ShellMenuTake::Ready;
	}
	return request.status == ShellMenuStatus::Building ? ShellMenuTake::Waiting : ShellMenuTake::Unusable;
}

// Releases the request's IContextMenu on the shell thread, and invokes the
// chosen command there. Both must happen in the apartment that built the
// menu; shell extensions resolve their state from it.
void FinishShellCommand(const std::shared_ptr<ShellMenuRequest>& request, HWND owner,
	POINT position, UINT command)
{
	if (!request) return;
	request->abandoned = true;
	std::shared_ptr<ShellMenuRequest> action = request;
	sillune::platform::windows::ShellMenuThread::Post([action, owner, position, command] {
		DesktopShellMenu menu;
		SilluneWidgetMenu::OrganizerShellMenuSource source;
		{
			std::lock_guard lock(action->lock);
			menu = std::move(action->menu);
			source = action->source;
		}
		// Destroying menu at return releases the COM objects on this thread.
		if (!IsShellCommand(command)) return;
		if (source.invoked) source.invoked(command - kShellCommandFirst);
		else InvokeShellMenuCommand(menu.context.Get(), owner, position, command);
	});
}

void AddCalendarThemeItems(MenuState* state)
{
	state->items =
	{
		{ L"样式一", 13, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 0 },
		{ L"样式二", 14, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 1 },
		{ L"样式三", 15, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 2 },
		{ L"样式四", 16, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 3 },
		{ L"样式五", SilluneWidgetMenu::CalendarSquareCommand, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 4 },
		{ L"样式六", SilluneWidgetMenu::CalendarSquareCommand + 1, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 5 },
		{ L"样式七", SilluneWidgetMenu::CalendarSquareCommand + 2, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 6 },
		{ L"样式八", SilluneWidgetMenu::CalendarSquareCommand + 3, MenuKind::CalendarTheme, MenuIcon::None, false, state->calendarTheme == 7 }
	};
}

void AddTimeStyleItems(MenuState* state)
{
	state->items =
	{
		{ L"\u6837\u5f0f\u4e00", 15, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 0 },
		{ L"\u6837\u5f0f\u4e8c", 16, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 1 },
		{ L"\u6837\u5f0f\u4e09", 17, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 2 },
		// Commands stay 15 + clock::Style; the two retired styles (18, 19) are not listed.
		{ L"\u6837\u5f0f\u56db", 20, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 5 },
		{ L"\u6837\u5f0f\u4e94", 21, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 6 },
		{ L"时钟·经典", 22, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 7 },
		{ L"时钟·数字", 23, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 8 },
		{ L"时钟·简约", 24, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 9 },
		{ L"时钟·方形", 25, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 10 },
		{ L"时钟·城市", 26, MenuKind::TimeStyle, MenuIcon::None, false, state->timeStyle == 11 }
	};
}

void AddSpectrumStyleItems(MenuState* state)
{
	state->items =
	{
		{ L"样式一", 30, MenuKind::SpectrumStyle, MenuIcon::None, false, state->timeStyle == 0 },
		{ L"样式二", 31, MenuKind::SpectrumStyle, MenuIcon::None, false, state->timeStyle == 1 },
		{ L"样式三", 32, MenuKind::SpectrumStyle, MenuIcon::None, false, state->timeStyle == 2 }
	};
}

// The weather widget's current style (1 to 4) while its menu is open.
int weatherMenuStyle = 0;
void AddWeatherStyleItems(MenuState* state)
{
	const UINT first = SilluneWidgetMenu::WeatherStyleCommand;
	state->items =
	{
		{ L"样式一", first, MenuKind::WeatherStyle, MenuIcon::None, false, weatherMenuStyle == 1 },
		{ L"样式二", first + 1, MenuKind::WeatherStyle, MenuIcon::None, false, weatherMenuStyle == 2 },
		{ L"样式三", first + 2, MenuKind::WeatherStyle, MenuIcon::None, false, weatherMenuStyle == 3 },
		{ L"样式四", first + 3, MenuKind::WeatherStyle, MenuIcon::None, false, weatherMenuStyle == 4 }
	};
}

// The performance widget's current style (1 or 2) while its menu is open.
int performanceMenuStyle = 0;
void AddPerformanceStyleItems(MenuState* state)
{
	const UINT first = SilluneWidgetMenu::PerformanceStyleCommand;
	state->items =
	{
		{ L"样式一", first, MenuKind::PerformanceStyle, MenuIcon::None, false, performanceMenuStyle == 1 },
		{ L"样式二", first + 1, MenuKind::PerformanceStyle, MenuIcon::None, false, performanceMenuStyle == 2 },
		{ L"样式三", first + 2, MenuKind::PerformanceStyle, MenuIcon::None, false, performanceMenuStyle == 3 }
	};
}

// The styles of the widget whose ShowPanel menu is open, and the one in use (from 1).
std::vector<std::wstring> panelMenuStyles;
int panelMenuStyle = 0;
void AddPanelStyleItems(MenuState* state)
{
	state->items.clear();
	for (std::size_t index = 0; index < panelMenuStyles.size(); ++index)
		state->items.push_back({ panelMenuStyles[index], SilluneWidgetMenu::PanelStyleCommand + static_cast<UINT>(index),
			MenuKind::PanelStyle, MenuIcon::None, false, panelMenuStyle == static_cast<int>(index) + 1 });
}

bool IsActionSubmenu(MenuKind kind)
{
	return kind == MenuKind::PanelStyle || kind == MenuKind::PerformanceStyle || kind == MenuKind::WeatherStyle || kind == MenuKind::DockSystemIcons || kind == MenuKind::SpectrumStyle || kind == MenuKind::Material || kind == MenuKind::CalendarTheme ||
		kind == MenuKind::OrganizerDisplay || kind == MenuKind::OrganizerDeletion || kind == MenuKind::OrganizerType || kind == MenuKind::TimeStyle ||
		kind == MenuKind::ShellDesktop;
}

int ItemHeight(const MenuState* state, const MenuItem& item)
{
	return Scale(state, item.separator ? (state->compact ? 7 : 9) : state->rowHeight);
}

int Padding(const MenuState* state) { return state->compact ? 6 : kPadding; }

int ContentHeight(const MenuState* state)
{
	int height = Scale(state, Padding(state) * 2);
	const int end = min(static_cast<int>(state->items.size()),
		state->scrollOffset + state->visibleRows);
	for (int index = state->scrollOffset; index < end; ++index)
		height += ItemHeight(state, state->items[index]);
	return height;
}

// How many rows fit in the work area, at least a usable few even on a screen
// too small for the menu.
int MaximumRows(const MenuState* state, const RECT& work)
{
	return max(5, (work.bottom - work.top - Scale(state, Padding(state) * 2)) /
		Scale(state, state->rowHeight));
}

RECT ItemRect(const MenuState* state, int wanted)
{
	RECT rect = { 0, 0, 0, 0 };
	int top = Scale(state, Padding(state));
	const int end = min(static_cast<int>(state->items.size()),
		state->scrollOffset + state->visibleRows);
	for (int index = state->scrollOffset; index < end; ++index)
	{
		const int height = ItemHeight(state, state->items[index]);
		if (index == wanted)
		{
			SetRect(&rect, Scale(state, 5), top,
				state->width - Scale(state, 5), top + height);
			return rect;
		}
		top += height;
	}
	return rect;
}

int HitTest(const MenuState* state, POINT point)
{
	const int end = min(static_cast<int>(state->items.size()),
		state->scrollOffset + state->visibleRows);
	for (int index = state->scrollOffset; index < end; ++index)
	{
		const RECT rect = ItemRect(state, index);
		if (PtInRect(&rect, point))
			return state->items[index].separator || !state->items[index].enabled ? -1 : index;
	}
	return -1;
}

bool CursorInside(HWND window)
{
	RECT rect;
	if (!GetWindowRect(window, &rect)) return false;
	POINT cursor;
	if (!GetCursorPos(&cursor)) return false;
	return PtInRect(&rect, cursor) != FALSE;
}

bool CursorNear(HWND window)
{
	RECT rect;
	if (!GetWindowRect(window, &rect)) return false;
	InflateRect(&rect, kSubmenuKeepAlivePadding, kSubmenuKeepAlivePadding);
	POINT cursor;
	if (!GetCursorPos(&cursor)) return false;
	return PtInRect(&rect, cursor) != FALSE;
}

void ArmSubmenuClose(MenuState* state)
{
	if (IsActionSubmenu(state->kind))
		SetTimer(state->window, kSubmenuCloseTimer, kSubmenuCloseDelayMs, nullptr);
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, Gdiplus::RectF rect, float radius)
{
	const float diameter = radius * 2.0f;
	path.AddArc(rect.X, rect.Y, diameter, diameter, 180.0f, 90.0f);
	path.AddArc(rect.GetRight() - diameter, rect.Y, diameter, diameter, 270.0f, 90.0f);
	path.AddArc(rect.GetRight() - diameter, rect.GetBottom() - diameter,
		diameter, diameter, 0.0f, 90.0f);
	path.AddArc(rect.X, rect.GetBottom() - diameter, diameter, diameter, 90.0f, 90.0f);
	path.CloseFigure();
}

void DrawIcon(Gdiplus::Graphics& graphics, MenuIcon icon, float x, float y, bool enabled, std::uint32_t rgb)
{
    using sillune::platform::windows::icon_art::Icon;
    Icon art;
    switch (icon)
    {
    case MenuIcon::Size: art = Icon::Size; break;
    case MenuIcon::Position: art = Icon::Position; break;
    case MenuIcon::Color: art = Icon::Color; break;
    case MenuIcon::Lock: art = Icon::Lock; break;
    case MenuIcon::Close: art = Icon::Close; break;
    case MenuIcon::Center: art = Icon::Center; break;
    case MenuIcon::Refresh: art = Icon::Refresh; break;
    case MenuIcon::Create: art = Icon::Create; break;
    case MenuIcon::Material: art = Icon::Material; break;
    case MenuIcon::Settings: art = Icon::Settings; break;
    case MenuIcon::Reset: art = Icon::Reset; break;
    case MenuIcon::Pin: art = Icon::Pin; break;
    default: return;
    }
    sillune::platform::windows::icon_art::Draw(graphics, art, x, y, 18.0f,
        Gdiplus::Color(enabled ? 255 : 105, static_cast<BYTE>((rgb >> 16) & 255),
            static_cast<BYTE>((rgb >> 8) & 255), static_cast<BYTE>(rgb & 255)));
}
void DrawMenu(MenuState* state, HDC hdc)
{
	RECT client;
	GetClientRect(state->window, &client);
	Gdiplus::Bitmap buffer(client.right, client.bottom, PixelFormat32bppPARGB);
	Gdiplus::Graphics graphics(&buffer);
	graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
	graphics.ScaleTransform(static_cast<Gdiplus::REAL>(state->scale),
		static_cast<Gdiplus::REAL>(state->scale));

	const auto theme = sillune::platform::windows::WindowsTheme();
	const auto color = [](std::uint32_t rgb, BYTE alpha = 255) {
		return Gdiplus::Color(alpha, static_cast<BYTE>((rgb >> 16) & 255),
			static_cast<BYTE>((rgb >> 8) & 255), static_cast<BYTE>(rgb & 255));
	};
	Gdiplus::SolidBrush background(color(theme.panel));
	graphics.FillRectangle(&background, Gdiplus::RectF(0.0f, 0.0f,
		static_cast<Gdiplus::REAL>(client.right / state->scale),
		static_cast<Gdiplus::REAL>(client.bottom / state->scale)));

	sillune::platform::windows::direct_write::Style textStyle;
	textStyle.size = state->compact ? 13.0f : 14.0f;
	textStyle.flags |= DT_END_ELLIPSIS;
	Gdiplus::SolidBrush hoverBrush(color(theme.hover, theme.dark ? 28 : 18));
	Gdiplus::Pen divider(color(theme.divider, theme.dark ? 42 : 32), 1.0f);

	const int end = min(static_cast<int>(state->items.size()),
		state->scrollOffset + state->visibleRows);
	// Shell submenus are text-only unless Explorer supplied menu bitmaps;
	// reserve the icon column only when at least one row will fill it.
	bool reserveIcons = state->kind != MenuKind::ShellDesktop;
	if (!reserveIcons)
	{
		for (int index = state->scrollOffset; index < end; ++index)
		{
			if (state->items[index].shellIcon)
			{
				reserveIcons = true;
				break;
			}
		}
	}
	for (int index = state->scrollOffset; index < end; ++index)
	{
		const MenuItem& item = state->items[index];
		const RECT physical = ItemRect(state, index);
		Gdiplus::RectF rect(
			static_cast<Gdiplus::REAL>(physical.left / state->scale),
			static_cast<Gdiplus::REAL>(physical.top / state->scale),
			static_cast<Gdiplus::REAL>((physical.right - physical.left) / state->scale),
			static_cast<Gdiplus::REAL>((physical.bottom - physical.top) / state->scale));
		if (item.separator)
		{
			const float lineY = rect.Y + rect.Height / 2.0f;
			graphics.DrawLine(&divider, rect.X + 4, lineY, rect.GetRight() - 4, lineY);
			continue;
		}
		if (index == state->hover)
		{
			Gdiplus::GraphicsPath path;
			AddRoundedRect(path, rect, 5.0f);
			graphics.FillPath(&hoverBrush, &path);
		}

		const float iconX = rect.X + 12.0f;
		const float iconY = rect.Y + (rect.Height - 18.0f) / 2.0f;
		// The bitmap was copied on the shell thread; the GDI+ view of it is
		// created here so it is owned by the thread that draws and shuts GDI+
		// down.
		bool drewShellIcon = false;
		if (item.shellIcon)
		{
			Gdiplus::Bitmap shellBitmap(item.shellIcon->handle, nullptr);
			if (shellBitmap.GetLastStatus() == Gdiplus::Ok)
			{
				graphics.DrawImage(&shellBitmap, Gdiplus::RectF(iconX, iconY, 18.0f, 18.0f),
					0.0f, 0.0f, static_cast<Gdiplus::REAL>(shellBitmap.GetWidth()),
					static_cast<Gdiplus::REAL>(shellBitmap.GetHeight()), Gdiplus::UnitPixel);
				drewShellIcon = true;
			}
		}
		if (!drewShellIcon)
			DrawIcon(graphics, item.icon, iconX, iconY, item.enabled, theme.foreground);
		const float textInset = state->compact ? 12.0f : (reserveIcons ? 42.0f : 12.0f);
		Gdiplus::RectF textRect(rect.X + textInset, rect.Y,
			rect.Width - textInset - (state->compact ? 12.0f : 26.0f), rect.Height);
		sillune::platform::windows::direct_write::Draw(graphics, item.label, textRect,
			item.enabled ? color(theme.foreground) : color(theme.secondary), textStyle);

		Gdiplus::Pen markPen(color(theme.foreground, theme.dark ? 220 : 180), 1.5f);
		if (item.command == 0 && item.submenu != MenuKind::Root)
		{
			const float arrowX = rect.GetRight() - 17.0f;
			const float arrowY = rect.Y + rect.Height / 2.0f;
			graphics.DrawLine(&markPen, arrowX - 2, arrowY - 4, arrowX + 2, arrowY);
			graphics.DrawLine(&markPen, arrowX + 2, arrowY, arrowX - 2, arrowY + 4);
		}
		if (item.checked)
		{
			const float checkX = rect.GetRight() - 21.0f;
			const float checkY = rect.Y + rect.Height / 2.0f;
			graphics.DrawLine(&markPen, checkX - 4, checkY, checkX - 1, checkY + 3);
			graphics.DrawLine(&markPen, checkX - 1, checkY + 3, checkX + 5, checkY - 4);
		}
	}

	Gdiplus::Graphics target(hdc);
	target.SetPageUnit(Gdiplus::UnitPixel);
	target.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
	target.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
	target.DrawImage(&buffer, Gdiplus::Rect(0, 0, client.right, client.bottom),
		0, 0, client.right, client.bottom, Gdiplus::UnitPixel);
}

UINT GetMenuWindowDpi(HWND window)
{
	return window ? GetDpiForWindow(window) : 0;
}

// Grows (or shrinks) the open menu to the rows it now holds, keeping its top
// edge unless the work area would be exceeded.
void ResizeToContent(MenuState* state)
{
	MONITORINFO monitorInfo{};
	monitorInfo.cbSize = sizeof(monitorInfo);
	if (!GetMonitorInfo(MonitorFromWindow(state->window, MONITOR_DEFAULTTONEAREST),
		&monitorInfo))
		return;
	state->scrollOffset = 0;
	state->visibleRows = min(static_cast<int>(state->items.size()),
		MaximumRows(state, monitorInfo.rcWork));
	state->height = ContentHeight(state);
	RECT rect{};
	GetWindowRect(state->window, &rect);
	int top = rect.top;
	if (top + state->height > monitorInfo.rcWork.bottom)
		top = max(monitorInfo.rcWork.top, monitorInfo.rcWork.bottom - state->height);
	SetWindowPos(state->window, nullptr, rect.left, top, state->width, state->height,
		SWP_NOZORDER | SWP_NOACTIVATE);
	SetWindowRgn(state->window, CreateRoundRectRgn(0, 0, state->width + 1,
		state->height + 1, Scale(state, 10), Scale(state, 10)), TRUE);
	InvalidateRect(state->window, nullptr, FALSE);
}

// Called by the submenu's timer while it shows the loading row.
void PollShellMenu(MenuState* state)
{
	if (!state->waitingForShellMenu || !state->organizer.shellMenu) return;
	std::vector<MenuItem> items;
	const ShellMenuTake take = TakeShellMenuItems(*state->organizer.shellMenu, items);
	if (take == ShellMenuTake::Waiting) return;
	KillTimer(state->window, kShellMenuPollTimer);
	state->waitingForShellMenu = false;
	if (take != ShellMenuTake::Ready || items.empty())
		items = { ShellMenuPlaceholder(L"Windows 菜单不可用") };
	state->items = std::move(items);
	state->hover = -1;
	state->pressed = -1;
	ResizeToContent(state);
}

UINT ShowPopup(HWND owner, POINT position, MenuKind kind,
	int x, int y, int scalePercent, bool locked,
	const std::vector<MenuItem>* rootItems = nullptr, bool frosted = false,
	int calendarTheme = 0, int timeStyle = 0, bool compact = false,
	SilluneWidgetMenu::Scope scope = SilluneWidgetMenu::Scope::Desktop, OrganizerMenuOptions organizer = {}, int clockMaterial = -1);

void OpenSubmenu(MenuState* state, int index)
{
	if (state->childOpen || index < 0 || index >= static_cast<int>(state->items.size())) return;
	MenuItem& item = state->items[index];
	if (item.command || item.submenu == MenuKind::Root) return;
	state->childOpen = true;
	// Explorer's menu is already being built on the shell thread, started when
	// the root menu opened. Take the rows if they are in, and otherwise let
	// the child show its placeholder and wait for them. They are kept in
	// item.children so reopening the submenu stays instant.
	std::vector<MenuItem> shellItems;
	if (item.submenu == MenuKind::ShellDesktop && item.children.empty() &&
		state->organizer.shellMenu)
	{
		switch (TakeShellMenuItems(*state->organizer.shellMenu, shellItems))
		{
		case ShellMenuTake::Ready:
			item.children = std::move(shellItems);
			if (item.children.empty())
				item.children.push_back(ShellMenuPlaceholder(L"Windows 菜单不可用"));
			break;
		case ShellMenuTake::Unusable:
			item.children.push_back(ShellMenuPlaceholder(L"Windows 菜单不可用"));
			break;
		case ShellMenuTake::Waiting:
			break;
		}
	}
	const std::vector<MenuItem>* children = item.children.empty() ? nullptr : &item.children;
	RECT row = ItemRect(state, index);
	POINT child = { state->width - Scale(state, kSubmenuOverlap), row.top };
	ClientToScreen(state->window, &child);
	const UINT command = ShowPopup(state->window, child, item.submenu,
		state->x, state->y, state->scalePercent, state->locked, children,
		state->frosted, state->calendarTheme, state->timeStyle, false, state->scope, state->organizer, state->clockMaterial);
	state->childOpen = false;
	if (command)
	{
		state->result = command;
		state->done = true;
	}
	SetCapture(state->window);
	if (!state->keepOwnerFocus && !state->keepDesktopFocus) SetForegroundWindow(state->window);
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	MenuState* state = reinterpret_cast<MenuState*>(
		GetWindowLongPtr(window, GWLP_USERDATA));
	if (message == WM_NCCREATE)
	{
		const CREATESTRUCT* create = reinterpret_cast<const CREATESTRUCT*>(lParam);
		state = reinterpret_cast<MenuState*>(create->lpCreateParams);
		state->window = window;
		SetWindowLongPtr(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
	}
	if (!state) return DefWindowProc(window, message, wParam, lParam);

	switch (message)
	{
	case WM_MOUSEACTIVATE:
		if (state->keepOwnerFocus || state->keepDesktopFocus) return MA_NOACTIVATE;
		break;
	case WM_CAPTURECHANGED:
		if (state->keepOwnerFocus && reinterpret_cast<HWND>(lParam) != window) state->done = true;
		break;
	case WM_ACTIVATEAPP:
		if (!wParam) state->done = true;
		break;
	case WM_CANCELMODE:
	case WM_DESTROY:
		state->done = true;
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
	{
		PAINTSTRUCT paint;
		HDC hdc = BeginPaint(window, &paint);
		DrawMenu(state, hdc);
		EndPaint(window, &paint);
		return 0;
	}
	case WM_MOUSEMOVE:
	{
		TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, window, 0 };
		TrackMouseEvent(&track);
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		const int hover = HitTest(state, point);
		if (IsActionSubmenu(state->kind))
		{
			KillTimer(window, kSubmenuCloseTimer);
			// The submenu holds capture, so moves over the parent arrive here.
			// Arm the hand-off once: re-arming on every move kept the submenu
			// open for as long as the pointer kept moving.
			bool leaving = false;
			if (hover < 0)
			{
				POINT parentPoint = point;
				MapWindowPoints(window, state->owner, &parentPoint, 1);
				auto* parent = reinterpret_cast<MenuState*>(
					GetWindowLongPtr(state->owner, GWLP_USERDATA));
				RECT rect;
				GetClientRect(state->owner, &rect);
				leaving = parent && PtInRect(&rect, parentPoint) &&
					HitTest(parent, parentPoint) != parent->hover;
			}
			if (!leaving && state->parentHoverArmed)
			{
				KillTimer(window, kParentHoverTimer);
				state->parentHoverArmed = false;
			}
			else if (leaving && !state->parentHoverArmed)
			{
				SetTimer(window, kParentHoverTimer, 90, nullptr);
				state->parentHoverArmed = true;
			}
		}
		if (hover != state->hover)
		{
			state->hover = hover;
			InvalidateRect(window, nullptr, FALSE);
			KillTimer(window, 1);
			// Explorer's own menu nests (查看, 新建, 发送到), so a shell submenu
			// window opens the level below it as well. Built-in submenus carry
			// no children until they are shown, so they keep using their kind.
			if (hover >= 0 && !state->items[hover].command &&
				(IsActionSubmenu(state->items[hover].submenu) ||
					!state->items[hover].children.empty()))
				SetTimer(window, 1, 180, nullptr);
		}
		return 0;
	}
	case WM_MOUSELEAVE:
		if (state->childOpen) return 0;
		if (IsActionSubmenu(state->kind))
		{
			ArmSubmenuClose(state);
			return 0;
		}
		KillTimer(window, 1);
		state->hover = -1;
		InvalidateRect(window, nullptr, FALSE);
		return 0;
	case WM_TIMER:
		if (wParam == kShellMenuPollTimer)
		{
			PollShellMenu(state);
			return 0;
		}
		if (wParam == kParentHoverTimer)
		{
			KillTimer(window, kParentHoverTimer);
			state->parentHoverArmed = false;
			POINT point;
			GetCursorPos(&point);
			ScreenToClient(state->owner, &point);
			auto* parent = reinterpret_cast<MenuState*>(
				GetWindowLongPtr(state->owner, GWLP_USERDATA));
			RECT rect;
			GetClientRect(state->owner, &rect);
			if (parent && !CursorInside(window) && PtInRect(&rect, point) &&
				HitTest(parent, point) != parent->hover)
			{
				state->done = true;
				PostMessage(state->owner, WM_MOUSEMOVE, 0, MAKELPARAM(point.x, point.y));
			}
		}
		if (wParam == 1)
		{
			KillTimer(window, 1);
			OpenSubmenu(state, state->hover);
		}
		if (wParam == kSubmenuCloseTimer)
		{
			KillTimer(window, kSubmenuCloseTimer);
			if (!CursorNear(window) && !CursorNear(state->owner)) state->done = true;
		}
		return 0;
	case WM_MOUSEWHEEL:
		if (state->kind == MenuKind::Size &&
			static_cast<int>(state->items.size()) > state->visibleRows)
		{
			const int direction = GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? -1 : 1;
			state->scrollOffset = min(
				max(0, state->scrollOffset + direction),
				static_cast<int>(state->items.size()) - state->visibleRows);
			state->hover = -1;
			InvalidateRect(window, nullptr, FALSE);
		}
		return 0;
	case WM_LBUTTONDOWN:
	case WM_RBUTTONDOWN:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		RECT client;
		GetClientRect(window, &client);
		if (!PtInRect(&client, point))
		{
			state->done = true;
			if (IsActionSubmenu(state->kind))
			{
				POINT screenPoint = point;
				ClientToScreen(window, &screenPoint);
				RECT parentRect;
				GetWindowRect(state->owner, &parentRect);
				if (!PtInRect(&parentRect, screenPoint))
					PostMessage(state->owner, WM_CLOSE, 0, 0);
			}
		}
		else if (message == WM_LBUTTONDOWN)
			state->pressed = HitTest(state, point);
		return 0;
	}
	case WM_LBUTTONUP:
	{
		POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		const int index = HitTest(state, point);
		if (state->pressed != index)
		{
			state->pressed = -1;
			return 0;
		}
		state->pressed = -1;
		if (index < 0) return 0;
		const MenuItem& item = state->items[index];
		if (item.command)
		{
			state->result = item.command;
			state->done = true;
			return 0;
		}
		if (item.submenu != MenuKind::Root &&
			(state->kind == MenuKind::Root || !item.children.empty()))
			OpenSubmenu(state, index);
		return 0;
	}
	case WM_KEYDOWN:
		if (wParam == VK_ESCAPE)
		{
			state->done = true;
			return 0;
		}
		if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_HOME || wParam == VK_END)
		{
			const int count = static_cast<int>(state->items.size());
			const int direction = wParam == VK_UP || wParam == VK_END ? -1 : 1;
			int next = state->hover;
			if (wParam == VK_HOME || wParam == VK_END || next < 0) next = direction > 0 ? -1 : 0;
			for (int step = 0; step < count; ++step) {
				next = (next + direction + count) % count;
				if (state->items[next].separator || !state->items[next].enabled) continue;
				state->hover = next;
				if (next < state->scrollOffset) state->scrollOffset = next;
				if (next >= state->scrollOffset + state->visibleRows) state->scrollOffset = next - state->visibleRows + 1;
				InvalidateRect(window, nullptr, FALSE);
				break;
			}
			return 0;
		}
		if ((wParam == VK_RETURN || wParam == VK_SPACE || wParam == VK_RIGHT) && state->hover >= 0)
		{
			const auto& item = state->items[state->hover];
			if (item.enabled && !item.separator) {
				if (item.command && wParam != VK_RIGHT) { state->result = item.command; state->done = true; }
				else if (!item.command && item.submenu != MenuKind::Root) OpenSubmenu(state, state->hover);
			}
			return 0;
		}
		break;
	case WM_CLOSE:
		state->done = true;
		return 0;
	}
	return DefWindowProc(window, message, wParam, lParam);
}

bool RegisterWindowClass()
{
	static bool registered = false;
	if (registered) return true;
	WNDCLASSEX windowClass{};
	windowClass.cbSize = sizeof(windowClass);
	windowClass.style = CS_DROPSHADOW;
	windowClass.lpfnWndProc = WindowProc;
	windowClass.hInstance = GetModuleHandle(nullptr);
	windowClass.hCursor = LoadCursor(nullptr, IDC_ARROW);
	windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
	windowClass.lpszClassName = kWindowClass;
	registered = RegisterClassEx(&windowClass) != 0 ||
		GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
	return registered;
}

bool IsMenuWindow(HWND window)
{
	wchar_t name[64]{};
	return window && GetClassNameW(window, name, 64) && wcscmp(name, kWindowClass) == 0;
}

UINT ShowPopup(HWND owner, POINT position, MenuKind kind,
	int x, int y, int scalePercent, bool locked,
	const std::vector<MenuItem>* rootItems, bool frosted, int calendarTheme, int timeStyle, bool compact,
	SilluneWidgetMenu::Scope scope, OrganizerMenuOptions organizer, int clockMaterial)
{
	if (!RegisterWindowClass()) return 0;
	// Own the graphics lifetime as well as the modal window. Some callers
	// render their widget with DirectWrite and have no GDI+ session of their own.
	struct GraphicsSession {
		ULONG_PTR token = 0;
		GraphicsSession() {
			Gdiplus::GdiplusStartupInput input;
			if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) token = 0;
		}
		~GraphicsSession() { if (token) Gdiplus::GdiplusShutdown(token); }
	} graphicsSession;
	if (!graphicsSession.token) return 0;
	MenuState state;
	state.owner = owner;
	wchar_t ownerClass[32]{};
	GetClassNameW(owner, ownerClass, 32);
	state.keepOwnerFocus = lstrcmpiW(ownerClass, L"EDIT") == 0;
	if (!state.keepOwnerFocus && IsMenuWindow(owner)) {
		// A submenu lives under a menu that already made the foreground
		// decision; activating the submenu itself would undo that decision.
		auto* parent = reinterpret_cast<MenuState*>(GetWindowLongPtrW(owner, GWLP_USERDATA));
		if (parent && parent->keepDesktopFocus) {
			state.keepDesktopFocus = true;
		}
	} else if (!state.keepOwnerFocus &&
	           sillune::platform::windows::desktop_level::OwnDesktopInteraction(owner) &&
	           sillune::platform::windows::desktop_level::DesktopForeground()) {
		// Keep activation on the desktop widget, not on the popup. A widget
		// that deliberately uses WS_EX_NOACTIVATE (the spectrum, clock and
		// weather) must stay non-activating; mouse capture still works and
		// keyboard input is best-effort in that case.
		state.keepDesktopFocus = true;
		if (!(GetWindowLongPtrW(owner, GWL_EXSTYLE) & WS_EX_NOACTIVATE))
			SetForegroundWindow(owner);
	}
	state.kind = kind;
	state.scope = scope;
	state.x = x;
	state.y = y;
	state.scalePercent = scalePercent;
	state.locked = locked;
	state.frosted = frosted;
	state.calendarTheme = calendarTheme;
	state.timeStyle = timeStyle;
	state.clockMaterial = clockMaterial;
	state.organizer = organizer;
	state.compact = compact && kind == MenuKind::Root;
	state.rowHeight = state.compact ? 30 : kind == MenuKind::Root ? kRootRowHeight : kSubmenuRowHeight;
	state.width = state.compact ? 176 : kind == MenuKind::Root ? kRootWidth :
		kind == MenuKind::OrganizerDeletion ? kOrganizerDeletionWidth :
		kind == MenuKind::ShellDesktop ? kShellMenuWidth :
		IsActionSubmenu(kind) ? 190 : kSubmenuWidth;
	if (rootItems) state.items = *rootItems;
	else if (kind == MenuKind::ShellDesktop)
	{
		// Explorer's menu is still being built on the shell thread; the poll
		// timer started below replaces this row as soon as the rows land.
		if (state.organizer.shellMenu)
		{
			state.items = { ShellMenuPlaceholder(L"正在加载…") };
			state.waitingForShellMenu = true;
		}
		else state.items = { ShellMenuPlaceholder(L"Windows 菜单不可用") };
	}
	else if (kind == MenuKind::Root) AddRootItems(&state);
	else if (kind == MenuKind::Size) AddSizeItems(&state);
	else if (kind == MenuKind::Position) AddPositionItems(&state);
	else if (kind == MenuKind::CalendarTheme) AddCalendarThemeItems(&state);
	else if (kind == MenuKind::TimeStyle) AddTimeStyleItems(&state);
	else if (kind == MenuKind::SpectrumStyle) AddSpectrumStyleItems(&state);
	else if (kind == MenuKind::WeatherStyle) AddWeatherStyleItems(&state);
	else if (kind == MenuKind::PerformanceStyle) AddPerformanceStyleItems(&state);
	else if (kind == MenuKind::PanelStyle) AddPanelStyleItems(&state);
	else if (kind == MenuKind::OrganizerDisplay)
	{
		state.items = {
			{L"折叠",4,MenuKind::Root,MenuIcon::None,false,organizer.collapsed},
			{L"展开",5,MenuKind::Root,MenuIcon::None,false,!organizer.collapsed},
			{L"",0,MenuKind::Root,MenuIcon::None,true},
			{L"列表",6,MenuKind::Root,MenuIcon::None,false,organizer.list},
			{L"图标",7,MenuKind::Root,MenuIcon::None,false,!organizer.list}
		};
	}
	else if (kind == MenuKind::OrganizerDeletion)
	{
		state.items = {
			{L"从收纳盒移除（保留文件）", SilluneWidgetMenu::OrganizerRemoveIcon, MenuKind::Root, MenuIcon::None, false, false, organizer.canRemove},
			{L"", 0, MenuKind::Root, MenuIcon::None, true},
			{L"删除到回收站…", SilluneWidgetMenu::OrganizerDeleteIcon, MenuKind::Root, MenuIcon::None, false, false, organizer.canDelete}
		};
	}
	else if (kind == MenuKind::OrganizerType)
	{
		struct TypeRow { const wchar_t* label; sillune::organizer::CollectionCategory value; };
		static constexpr TypeRow rows[] = {
			{L"不设置", sillune::organizer::CollectionCategory::None},
			{L"应用", sillune::organizer::CollectionCategory::Application},
			{L"文档", sillune::organizer::CollectionCategory::Document},
			{L"图片", sillune::organizer::CollectionCategory::Image},
			{L"视频", sillune::organizer::CollectionCategory::Video},
			{L"音频", sillune::organizer::CollectionCategory::Audio},
			{L"压缩包", sillune::organizer::CollectionCategory::Archive},
			{L"文件夹", sillune::organizer::CollectionCategory::Folder},
			{L"其他", sillune::organizer::CollectionCategory::Other}
		};
		state.items.clear();
		for (const auto& row : rows)
			state.items.push_back({row.label,
				SilluneWidgetMenu::OrganizerTypeCommand + static_cast<UINT>(row.value),
				MenuKind::Root, MenuIcon::None, false, organizer.category == row.value});
	}
	else AddMaterialItems(&state);

	HDC dpiContext = GetDC(owner);
	const UINT windowDpi = GetMenuWindowDpi(owner);
	const UINT dpi = windowDpi ? windowDpi :
		(dpiContext ? GetDeviceCaps(dpiContext, LOGPIXELSX) : 96);
	if (dpiContext) ReleaseDC(owner, dpiContext);
	state.scale = dpi ? dpi / 96.0 : 1.0;
	MONITORINFO monitorInfo{};
	monitorInfo.cbSize = sizeof(monitorInfo);
	const HMONITOR monitor = MonitorFromPoint(position, MONITOR_DEFAULTTONEAREST);
	GetMonitorInfo(monitor, &monitorInfo);
	state.visibleRows = min(static_cast<int>(state.items.size()),
		MaximumRows(&state, monitorInfo.rcWork));
	if (kind == MenuKind::Size)
	{
		const int selected = min(25, max(0, (scalePercent - 50) / 10));
		state.scrollOffset = min(max(0, selected - state.visibleRows / 2),
			static_cast<int>(state.items.size()) - state.visibleRows);
	}
	state.width = Scale(&state, state.width);
	state.height = ContentHeight(&state);

	if (IsActionSubmenu(kind) && position.x + state.width > monitorInfo.rcWork.right)
	{
		RECT parentRect;
		GetWindowRect(owner, &parentRect);
		position.x = parentRect.left - state.width + Scale(&state, kSubmenuOverlap);
	}
	position.x = min(position.x, monitorInfo.rcWork.right - state.width);
	position.y = min(position.y, monitorInfo.rcWork.bottom - state.height);
	position.x = max(position.x, monitorInfo.rcWork.left);
	position.y = max(position.y, monitorInfo.rcWork.top);

	const bool noActivate = state.keepOwnerFocus || state.keepDesktopFocus;
	state.foregroundAtOpen = GetForegroundWindow();
	state.window = CreateWindowEx(
		WS_EX_TOOLWINDOW | WS_EX_TOPMOST | (noActivate ? WS_EX_NOACTIVATE : 0),
		kWindowClass,
		L"",
		WS_POPUP,
		position.x,
		position.y,
		state.width,
		state.height,
		owner,
		nullptr,
		GetModuleHandle(nullptr),
		&state);
	if (!state.window) return 0;
    using sillune::platform::windows::window_layer::Kind;
    sillune::platform::windows::window_layer::Register(state.window,
        scope == SilluneWidgetMenu::Scope::Application ? Kind::ExplicitTool : Kind::Popup, owner);

	const DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
	DwmSetWindowAttribute(state.window, DWMWA_WINDOW_CORNER_PREFERENCE,
		&corner, sizeof(corner));
	const int backdrop = 3;
	DwmSetWindowAttribute(state.window, static_cast<DWMWINDOWATTRIBUTE>(38),
		&backdrop, sizeof(backdrop));
	SetWindowRgn(state.window, CreateRoundRectRgn(0, 0,
		state.width + 1, state.height + 1, Scale(&state, 10), Scale(&state, 10)), TRUE);
	ShowWindow(state.window, noActivate ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
	// The layer policy demotes a topmost popup to the bottom of the normal
	// band so transient windows cannot float over applications. An owned menu
	// must then return directly above its owner; otherwise it stays under the
	// owner's glass and the desktop icon host, which clips the part that
	// extends past the organizer. Application-scope menus are explicit tools
	// and must stay topmost, so the tray menu cannot fall behind the taskbar.
	if (scope == SilluneWidgetMenu::Scope::Desktop) {
		sillune::platform::windows::desktop_level::KeepAbove(state.window, owner);
	}
	if (!noActivate) SetForegroundWindow(state.window);
	SetCapture(state.window);
	if (state.waitingForShellMenu)
	{
		SetTimer(state.window, kShellMenuPollTimer, kShellMenuPollMs, nullptr);
		// A small menu may already be built; check before the first tick.
		PollShellMenu(&state);
	}

	MSG message{};
    bool quit=false;
    // A popup created with a child EDIT is owned by its top-level ancestor.
    // Destroying that EDIT therefore does not necessarily destroy the popup.
    // Stop after the dispatched callback if the original owner has gone away.
    while (!state.done && IsWindow(state.owner) && IsWindow(state.window))
	{
        const int got=GetMessage(&message,nullptr,0,0);
        if(got<=0){quit=got==0;break;}
		if (state.keepDesktopFocus && state.foregroundAtOpen) {
			// The popup never activates, so WM_ACTIVATEAPP is not guaranteed.
			// Close when a real foreground change (Alt+Tab, another app) ends
			// the desktop interaction, but keep null/transient values untouched.
			const HWND foreground = GetForegroundWindow();
			if (foreground && foreground != state.foregroundAtOpen) {
				DWORD process = 0;
				GetWindowThreadProcessId(foreground, &process);
				if (process != GetCurrentProcessId()) state.done = true;
			}
		}
		if (state.done) break;
		if (noActivate && message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST)
			message.hwnd = state.window;
		TranslateMessage(&message);
		DispatchMessage(&message);
	}
	if (GetCapture() == state.window)
		ReleaseCapture();
	DestroyWindow(state.window);
	if (!quit && state.keepDesktopFocus && !IsMenuWindow(owner)) {
		// The click that closes a desktop menu can activate Explorer's host and
		// raise it above the whole desktop layer. Repair the layer on this
		// thread now; otherwise the components and their glass stay covered
		// until a foreground/reorder event or the periodic desktop timer runs,
		// which the user sees as the organizer flashing.
		sillune::platform::windows::desktop_level::RequestAll(true);
	}
    if(quit)PostQuitMessage(static_cast<int>(message.wParam));
	return state.result;
}
}

UINT SilluneWidgetMenu::Show(HWND owner, POINT position, int x, int y,
	int scalePercent, bool locked, int timeStyle, int material)
{
	return ShowPopup(owner, position, MenuKind::Root,
		x, y, scalePercent, locked, nullptr, false, false, timeStyle, false, Scope::Desktop, {}, material);
}

UINT SilluneWidgetMenu::ShowActions(HWND owner, POINT position, bool canRefresh,
	bool canCreate, bool compact, bool list, bool frosted, bool canMaterial,
	bool locked, bool canCalendarTheme, int calendarTheme, bool solid, const wchar_t* createLabel)
{
	std::vector<MenuItem> items;
	if (createLabel)
		items.push_back({ createLabel, CreateCommand, MenuKind::Root, MenuIcon::Create });
	if (canCalendarTheme)
		items.push_back({ L"\u65e5\u5386\u6837\u5f0f", 0, MenuKind::CalendarTheme, MenuIcon::Color });
	if (canMaterial)
		items.push_back({ L"\u6750\u8d28\u8bbe\u7f6e", 0, MenuKind::Material, MenuIcon::Material });
	if (canRefresh)
		items.push_back({ L"\u5237\u65b0\u5929\u6c14", 2, MenuKind::Root, MenuIcon::Refresh });
	if (canCreate)
	{
		items.push_back({ compact ? L"\u5c55\u5f00\u6a21\u5f0f" : L"\u6536\u7f29\u6a21\u5f0f",
			compact ? 5u : 4u, MenuKind::Root, MenuIcon::Size });
		items.push_back({ list ? L"\u56fe\u6807\u6a21\u5f0f" : L"\u5217\u8868\u6a21\u5f0f",
			list ? 7u : 6u, MenuKind::Root, MenuIcon::Size });
		items.push_back({ L"\u65b0\u5efa\u6536\u7eb3", 3, MenuKind::Root, MenuIcon::Create });
	}
	if (!items.empty())
		items.push_back({ L"", 0, MenuKind::Root, MenuIcon::None, true });
	items.push_back({ L"\u6253\u5f00\u8bbe\u7f6e", 11, MenuKind::Root, MenuIcon::Settings });
	items.push_back({ L"\u9501\u5b9a\u4f4d\u7f6e", 12, MenuKind::Root, MenuIcon::Lock, false, locked });
	items.push_back({ L"\u5173\u95ed\u7ec4\u4ef6", 1, MenuKind::Root, MenuIcon::Close });
	return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false,
		&items, frosted, calendarTheme,
		canCalendarTheme ? (solid ? kCalendarMaterialSolid : kCalendarMaterialGlass) : 0);
}
UINT SilluneWidgetMenu::ShowWeather(HWND owner, POINT position, int style, bool frosted, bool locked, const wchar_t* createLabel)
{
	std::vector<MenuItem> items{
		{ L"天气样式", 0, MenuKind::WeatherStyle, MenuIcon::Color },
		{ L"材质设置", 0, MenuKind::Material, MenuIcon::Material },
		{ L"刷新天气", 2, MenuKind::Root, MenuIcon::Refresh },
		{ L"", 0, MenuKind::Root, MenuIcon::None, true },
		{ L"打开设置", 11, MenuKind::Root, MenuIcon::Settings },
		{ L"锁定位置", 12, MenuKind::Root, MenuIcon::Lock, false, locked },
		{ L"关闭组件", 1, MenuKind::Root, MenuIcon::Close }
	};
	if (createLabel)
		items.insert(items.begin(), { createLabel, CreateCommand, MenuKind::Root, MenuIcon::Create });
	weatherMenuStyle = style;
	return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, frosted, 0, 0);
}
UINT SilluneWidgetMenu::ShowPerformance(HWND owner, POINT position, int style, bool frosted, bool locked, const wchar_t* createLabel)
{
	std::vector<MenuItem> items{
		{ L"性能样式", 0, MenuKind::PerformanceStyle, MenuIcon::Color },
		{ L"材质设置", 0, MenuKind::Material, MenuIcon::Material },
		{ L"", 0, MenuKind::Root, MenuIcon::None, true },
		{ L"打开设置", 11, MenuKind::Root, MenuIcon::Settings },
		{ L"锁定位置", 12, MenuKind::Root, MenuIcon::Lock, false, locked },
		{ L"关闭组件", 1, MenuKind::Root, MenuIcon::Close }
	};
	if (createLabel)
		items.insert(items.begin(), { createLabel, CreateCommand, MenuKind::Root, MenuIcon::Create });
	performanceMenuStyle = style;
	return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, frosted, 0, 0);
}
UINT SilluneWidgetMenu::ShowPanel(HWND owner, POINT position, const std::vector<PanelEntry>& actions, const wchar_t* styleTitle,
	const std::vector<std::wstring>& styles, int style, bool frosted, bool locked, const wchar_t* createLabel)
{
	std::vector<MenuItem> items;
	if (createLabel) items.push_back({ createLabel, CreateCommand, MenuKind::Root, MenuIcon::Create });
	for (std::size_t index = 0; index < actions.size(); ++index) {
		const auto icon = actions[index].icon == PanelIcon::Refresh ? MenuIcon::Refresh :
			actions[index].icon == PanelIcon::Reset ? MenuIcon::Reset : actions[index].icon == PanelIcon::Color ? MenuIcon::Color : MenuIcon::None;
		items.push_back({ actions[index].label, PanelActionCommand + static_cast<UINT>(index), MenuKind::Root, icon });
	}
	if (!actions.empty()) items.push_back({ L"", 0, MenuKind::Root, MenuIcon::None, true });
	items.push_back({ styleTitle, 0, MenuKind::PanelStyle, MenuIcon::Color });
	items.push_back({ L"材质设置", 0, MenuKind::Material, MenuIcon::Material });
	items.push_back({ L"", 0, MenuKind::Root, MenuIcon::None, true });
	items.push_back({ L"打开设置", 11, MenuKind::Root, MenuIcon::Settings });
	items.push_back({ L"锁定位置", 12, MenuKind::Root, MenuIcon::Lock, false, locked });
	items.push_back({ L"关闭组件", 1, MenuKind::Root, MenuIcon::Close });
	panelMenuStyles = styles;
	panelMenuStyle = style;
	return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, frosted, 0, 0);
}
UINT SilluneWidgetMenu::ShowSpectrum(HWND owner, POINT position, int style, int scalePercent, bool locked, int x, int y, const wchar_t* createLabel)
{
	std::vector<MenuItem> items{
		{ L"音频样式", 0, MenuKind::SpectrumStyle, MenuIcon::Color },
		{ L"组件大小", 0, MenuKind::Size, MenuIcon::Size },
		{ L"位置", 0, MenuKind::Position, MenuIcon::Position },
		{ L"", 0, MenuKind::Root, MenuIcon::None, true },
		{ L"打开设置", 11, MenuKind::Root, MenuIcon::Settings },
		{ L"锁定位置", 12, MenuKind::Root, MenuIcon::Lock, false, locked },
		{ L"关闭组件", 1, MenuKind::Root, MenuIcon::Close }
	};
	if (createLabel)
		items.insert(items.begin(), { createLabel, CreateCommand, MenuKind::Root, MenuIcon::Create });
	return ShowPopup(owner, position, MenuKind::Root, x, y, scalePercent, locked, &items, false, 0, style);
}
UINT SilluneWidgetMenu::ShowRadial(HWND owner, POINT position, bool frosted)
{
    std::vector<MenuItem> items {
        { L"\u6750\u8d28\u8bbe\u7f6e", 0, MenuKind::Material, MenuIcon::Material },
        { L"\u81ea\u5b9a\u4e49\u5feb\u6377\u952e", 13, MenuKind::Root, MenuIcon::Settings },
        { L"", 0, MenuKind::Root, MenuIcon::None, true },
        { L"\u6253\u5f00\u8bbe\u7f6e", 11, MenuKind::Root, MenuIcon::Settings },
        { L"\u5173\u95ed\u8f6e\u76d8", 1, MenuKind::Root, MenuIcon::Close }
    };
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, frosted, false);
}
UINT SilluneWidgetMenu::ShowOrganizer(HWND owner,POINT position,bool collapsed,bool list,bool frosted,bool locked,bool canDelete,bool canRemove,const std::vector<std::wstring>& selectedPaths,sillune::organizer::CollectionCategory category,bool canType)
{
    std::vector<MenuItem> items{
        {L"显示方式",0,MenuKind::OrganizerDisplay,MenuIcon::Size},
        {L"新建收纳盒",3,MenuKind::Root,MenuIcon::Create},
        {L"材质设置",0,MenuKind::Material,MenuIcon::Material}
    };
	// An icon submenu with two disabled rows only made the menu longer. Show it
	// when the click actually selected one or more desktop items.
	if (canDelete || canRemove)
		items.push_back({L"图标操作",0,MenuKind::OrganizerDeletion,MenuIcon::None});
    items.insert(items.end(),{
        {L"",0,MenuKind::Root,MenuIcon::None,true},
        // Disabled on the two desktop tabs: their role already decides what
        // they collect, while a custom box may stay manual ("不设置").
        {L"收纳类型",0,MenuKind::OrganizerType,MenuIcon::Settings,false,false,canType},
        {L"打开设置",11,MenuKind::Root,MenuIcon::Settings},
        {L"锁定收纳盒位置",12,MenuKind::Root,MenuIcon::Lock,false,locked},
        {L"关闭收纳盒…",1,MenuKind::Root,MenuIcon::Close}
    });
    // Explorer's own commands (view, sort, refresh, new, shell extensions)
    // stay one submenu away. Without a selection Explorer supplies the desktop
    // background menu; with a selection it supplies that item's menu. It is
    // built on the shell thread starting now, so looking at the root menu
    // hides the extension load that used to freeze the submenu.
    auto request = std::make_shared<ShellMenuRequest>();
    request->owner = owner;
    request->paths = selectedPaths;
    request->source = OrganizerShellMenuSourceCopy();
    OrganizerMenuOptions options{collapsed,list,canDelete,canRemove,category,canType};
    const bool hasShellMenu = request->source.labels || request->source.tree || HasDesktopShellMenu();
    if (hasShellMenu)
    {
        options.shellMenu = request;
        StartShellMenuBuild(request);
        const wchar_t* label=selectedPaths.empty()?L"Windows 桌面菜单":L"Windows 图标菜单";
        items.insert(items.begin(),MenuItem{label,0,MenuKind::ShellDesktop,MenuIcon::Settings});
    }
	const UINT command=ShowPopup(owner,position,MenuKind::Root,0,0,100,false,&items,frosted,0,0,false,Scope::Desktop,options);
    if (hasShellMenu)
    {
        // The apartment that built the menu invokes the command and releases
        // the IContextMenu afterwards; nothing shell-owned touches this thread.
        FinishShellCommand(request, owner, position, IsShellCommand(command) ? command : 0);
        if (IsShellCommand(command)) return 0;
    }
    return command;
}

UINT SilluneWidgetMenu::ShowItems(HWND owner, POINT position, const std::vector<Action>& actions, bool compact, Scope scope)
{
    if (actions.empty()) return 0;
    std::vector<MenuItem> items;
    for (const auto& action : actions)
        items.push_back({action.label, action.command, MenuKind::Root, MenuIcon::None,
            action.label.empty() && !action.command, false, action.enabled});
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, false, false, 0, compact, scope);
}

UINT SilluneWidgetMenu::ShowNotes(HWND owner, POINT position, bool frosted, bool locked)
{
    std::vector<MenuItem> items {
        { L"新建便签", 3, MenuKind::Root, MenuIcon::Create },
        { L"材质设置", 0, MenuKind::Material, MenuIcon::Material },
        { L"", 0, MenuKind::Root, MenuIcon::None, true },
        { L"打开设置", 11, MenuKind::Root, MenuIcon::Settings },
        { L"锁定位置", 12, MenuKind::Root, MenuIcon::Lock, false, locked },
        { L"关闭便签", 1, MenuKind::Root, MenuIcon::Close }
    };
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, frosted, false);
}

namespace {
UINT DockPopup(HWND owner, POINT position, bool frosted, bool none, bool startPinned,
               bool canPin, bool canRemove, bool canCloseWindow)
{
    using M = SilluneWidgetMenu;
    std::vector<MenuItem> items {
        { L"新建收纳", 40, MenuKind::Root, MenuIcon::Create },
        { L"材质设置", 0, MenuKind::Material, MenuIcon::Material },
    };
    if (canPin) items.push_back({L"固定到 Dock", 20, MenuKind::Root, MenuIcon::Pin});
    items.push_back({L"添加系统图标", 0, MenuKind::DockSystemIcons, MenuIcon::Create, false, false, true, {
        {L"开始菜单", M::AddStartMenu, MenuKind::Root, MenuIcon::None, false, startPinned, !startPinned},
        {L"此电脑", M::AddThisPC}, {L"回收站", M::AddRecycleBin}, {L"控制面板", M::AddControlPanel},
        {L"网络", M::AddNetwork}, {L"用户文件夹", M::AddUserFolder}
    }});
    items.push_back({L"", 0, MenuKind::Root, MenuIcon::None, true});
    items.push_back({L"打开设置", 11, MenuKind::Root, MenuIcon::Settings});
    if (canCloseWindow) items.push_back({L"关闭窗口", 24, MenuKind::Root, MenuIcon::Close});
    if (canRemove) items.push_back({L"移除图标", 21, MenuKind::Root, MenuIcon::Close});
    items.push_back({L"关闭 Dock", 1, MenuKind::Root, MenuIcon::Close});
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, frosted, false,
                     none ? kDockMaterialNone : kDockMaterialGlass);
}
}

UINT SilluneWidgetMenu::ShowDock(HWND owner, POINT position, bool frosted, bool none, bool startPinned)
{
    return DockPopup(owner, position, frosted, none, startPinned, false, false, false);
}

UINT SilluneWidgetMenu::ShowIsland(HWND owner, POINT position, bool frosted, bool none, bool editCountdown)
{
    std::vector<MenuItem> items {
        { L"材质设置", 0, MenuKind::Material, MenuIcon::Material },
        { L"", 0, MenuKind::Root, MenuIcon::None, true },
        { L"打开设置", 11, MenuKind::Root, MenuIcon::Settings },
        { L"关闭组件", 1, MenuKind::Root, MenuIcon::Close }
    };
    if (editCountdown) items.insert(items.begin(), { L"编辑倒数日", 12, MenuKind::Root, MenuIcon::Settings });
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, frosted, false,
        none ? kDockMaterialNone : kDockMaterialGlass);
}

UINT SilluneWidgetMenu::ShowDockItem(HWND owner, POINT position, bool pinned, bool removable,
                                  bool inCollection, bool dockActions, bool frosted, bool none, bool runningItem, bool startPinned)
{
    if (dockActions)
        return DockPopup(owner, position, frosted, none, startPinned, !pinned, pinned, runningItem);
    std::vector<MenuItem> items;
    if (!pinned)
        items.push_back({ L"固定到 Dock", 20, MenuKind::Root, MenuIcon::Pin });
    else
        items.push_back({ L"移除图标", 21, MenuKind::Root, MenuIcon::Close });
    items.push_back({ L"打开所在位置", 22, MenuKind::Root, MenuIcon::Position });
    if (inCollection)
    {
        items.push_back({ L"", 0, MenuKind::Root, MenuIcon::None, true });
        items.push_back({ L"移出收纳", 42, MenuKind::Root, MenuIcon::Close });
    }
    else if (removable)
    {
        items.push_back({ L"", 0, MenuKind::Root, MenuIcon::None, true });
        items.push_back({ L"从启动台移除", 23, MenuKind::Root, MenuIcon::Close });
    }
    if (runningItem) {
        items.push_back({ L"", 0, MenuKind::Root, MenuIcon::None, true });
        items.push_back({ L"关闭窗口", 24, MenuKind::Root, MenuIcon::Close });
    }
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, false, false);
}

UINT SilluneWidgetMenu::ShowLaunchpadAdd(HWND owner, POINT position)
{
    std::vector<MenuItem> items {
        { L"添加文件…", 30, MenuKind::Root, MenuIcon::Create },
        { L"新建收纳", 40, MenuKind::Root, MenuIcon::Create }
    };
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, false, false);
}

UINT SilluneWidgetMenu::ShowLaunchpadCollection(HWND owner, POINT position, bool dockActions, bool pinned)
{
    std::vector<MenuItem> items {
        { L"重命名", 40, MenuKind::Root, MenuIcon::Create },
        { L"", 0, MenuKind::Root, MenuIcon::None, true },
        { L"删除收纳", 41, MenuKind::Root, MenuIcon::Close }
    };
    if (dockActions) items.insert(items.begin(), {pinned ? L"从 Dock 移除" : L"添加到 Dock", pinned ? 45u : 44u,
        MenuKind::Root, MenuIcon::Pin});
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, false, false);
}

UINT SilluneWidgetMenu::ShowLaunchpadAddKind(HWND owner, POINT position)
{
    std::vector<MenuItem> items {
        { L"文件…", 30, MenuKind::Root, MenuIcon::Create },
        { L"文件夹…", 31, MenuKind::Root, MenuIcon::Create }
    };
    return ShowPopup(owner, position, MenuKind::Root, 0, 0, 100, false, &items, false, false);
}

UINT SilluneWidgetMenu::ShowScreenshotPin(HWND owner, POINT position)
{
    return ShowItems(owner, position, {{L"复制", 1}, {L"保存", 2}, {L"100% 缩放", 3}, {L"关闭", 4}});
}

UINT SilluneWidgetMenu::ShowTodayTodo(HWND owner,POINT position,bool item,bool writable,bool,bool frosted,bool locked,bool solid){
    std::vector<MenuItem> items;
    if(item){
        items.push_back({L"编辑待办",50,MenuKind::Root,MenuIcon::Settings,false,false,writable});
        items.push_back({L"删除待办",51,MenuKind::Root,MenuIcon::Close,false,false,writable});
        items.push_back({L"",0,MenuKind::Root,MenuIcon::None,true});
    }
    items.push_back({L"新建待办",52,MenuKind::Root,MenuIcon::Create,false,false,writable});
    items.push_back({L"材质设置",0,MenuKind::Material,MenuIcon::Material});
    items.push_back({L"",0,MenuKind::Root,MenuIcon::None,true});
    items.push_back({L"打开设置",11,MenuKind::Root,MenuIcon::Settings});
    items.push_back({L"锁定位置",12,MenuKind::Root,MenuIcon::Lock,false,locked});
    items.push_back({L"关闭组件",1,MenuKind::Root,MenuIcon::Close});
    return ShowPopup(owner,position,MenuKind::Root,0,0,100,false,&items,frosted,0,
        solid?kCalendarMaterialSolid:kCalendarMaterialGlass);
}

void SilluneWidgetMenu::SetOrganizerShellMenuSourceForTest(OrganizerShellMenuSource source)
{
	std::lock_guard lock(organizerShellMenuSourceLock);
	organizerShellMenuSource = std::move(source);
}
