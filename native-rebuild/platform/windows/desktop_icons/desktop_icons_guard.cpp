#include "platform/windows/desktop_icons/desktop_icons_guard.h"
#include "platform/windows/desktop_icons/desktop_icons_recovery.h"
#include <windows.h>
#include <shellapi.h>
#include <cstdlib>
#include <string>
#include <string_view>

namespace sillune::platform::windows::desktop_icons_guard {
namespace {
constexpr wchar_t LauncherName[] = L"SilluneLauncher.exe";

bool SameText(std::wstring_view left, std::wstring_view right) {
    return left.size() == right.size() &&
        CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(),
            static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

std::wstring ExecutablePath() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return {};
    path.resize(length);
    return path;
}

// 父进程可能已经退出，或 PID 被系统复用；创建时间用来确认它仍是原来那个进程。
unsigned long long CreationTime(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
    ULARGE_INTEGER value{};
    value.LowPart = created.dwLowDateTime;
    value.HighPart = created.dwHighDateTime;
    return value.QuadPart;
}

void WaitForOriginalProcess(DWORD pid, unsigned long long created) {
    if (!pid || !created) return;
    const HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;  // 父进程已经结束：直接恢复图标。
    if (CreationTime(process) == created) WaitForSingleObject(process, INFINITE);
    CloseHandle(process);
}

// 优先使用同目录的启动器（小进程，避免为看守再启动一份完整 Shell）；
// 启动器缺失时退回当前可执行文件，Shell 的入口同样识别看守开关。
std::wstring GuardExecutable() {
    const auto self = ExecutablePath();
    if (self.empty()) return {};
    const auto slash = self.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        const auto launcher = self.substr(0, slash + 1) + LauncherName;
        const DWORD attributes = GetFileAttributesW(launcher.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY))
            return launcher;
    }
    return self;
}
}

bool RunIfRequested(int& exitCode) {
    int count = 0;
    wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments) return false;
    const bool matched = count == 4 && SameText(arguments[1], Switch);
    std::wstring pidText, createdText;
    if (matched) {
        pidText = arguments[2];
        createdText = arguments[3];
    }
    LocalFree(arguments);
    if (!matched) return false;
    const DWORD pid = static_cast<DWORD>(std::wcstoul(pidText.c_str(), nullptr, 10));
    const unsigned long long created = std::wcstoull(createdText.c_str(), nullptr, 10);
    if (!pid || !created) {
        exitCode = 2;
        return true;
    }
    WaitForOriginalProcess(pid, created);
    // 重启时新实例可能已按自己的偏好接管桌面。
    if (!desktop_icons_recovery::HasRunningSilluneShell())
        desktop_icons_recovery::ShowDesktopIconLists();
    exitCode = 0;
    return true;
}

Guard::~Guard() {
    // 只释放句柄，让仍在运行的看守等到 Shell 退出后再检查桌面。
    if (process_) CloseHandle(static_cast<HANDLE>(process_));
}

void Guard::Ensure() {
    HANDLE process = static_cast<HANDLE>(process_);
    if (process) {
        if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) return;
        CloseHandle(process);
        process_ = nullptr;
    }
    const auto executable = GuardExecutable();
    if (executable.empty()) return;
    const unsigned long long created = CreationTime(GetCurrentProcess());
    if (!created) return;
    std::wstring command = L"\"" + executable + L"\" " + Switch + L" " +
        std::to_wstring(GetCurrentProcessId()) + L" " + std::to_wstring(created);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info))
        return;
    CloseHandle(info.hThread);
    process_ = info.hProcess;
}

void Guard::Stop() {
    HANDLE process = static_cast<HANDLE>(process_);
    if (!process) return;
    TerminateProcess(process, 0);
    WaitForSingleObject(process, 2000);
    CloseHandle(process);
    process_ = nullptr;
}
}
