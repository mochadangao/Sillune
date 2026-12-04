#include "platform/windows/desktop_icons/desktop_icons_recovery.h"
#include <windows.h>
#include <tlhelp32.h>

namespace sillune::platform::windows::desktop_icons_recovery {
namespace {
bool SameText(const wchar_t* left, const wchar_t* right) {
    return CompareStringOrdinal(left, -1, right, -1, TRUE) == CSTR_EQUAL;
}
bool HasClass(HWND window, const wchar_t* expected) {
    wchar_t name[32]{};
    const int length = GetClassNameW(window, name, static_cast<int>(ARRAYSIZE(name)));
    return length > 0 && CompareStringOrdinal(name, length, expected, -1, TRUE) == CSTR_EQUAL;
}
BOOL CALLBACK ShowLists(HWND window, LPARAM) {
    if (!HasClass(window, L"Progman") && !HasClass(window, L"WorkerW")) return TRUE;
    // 一个桌面宿主可能挂多个 SHELLDLL_DefView（多显示器或 Explorer 的旧实现）。
    for (HWND view = FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr); view;
         view = FindWindowExW(window, view, L"SHELLDLL_DefView", nullptr)) {
        for (HWND list = FindWindowExW(view, nullptr, L"SysListView32", nullptr); list;
             list = FindWindowExW(view, list, L"SysListView32", nullptr)) {
            ShowWindowAsync(list, SW_SHOWNOACTIVATE);
        }
    }
    return TRUE;
}
}
void ShowDesktopIconLists() {
    EnumWindows(ShowLists, 0);
}

bool HasRunningSilluneShell() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == GetCurrentProcessId()) continue;
            // 更名前后的 Shell 都可能仍在该机器上运行。
            if (SameText(entry.szExeFile, L"SilluneShell.exe") ||
                SameText(entry.szExeFile, L"LumeShell.exe")) {
                found = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}
}
