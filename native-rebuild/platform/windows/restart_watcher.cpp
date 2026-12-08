#include "platform/windows/restart_watcher.h"

#include <filesystem>
#include <iterator>
#include <string>

namespace sillune::platform::windows {
namespace {
// The old shell owns the single-instance mutex and the data files until it
// exits, so the replacement may only start after the wait completes.
constexpr DWORD ShellExitTimeoutMs = 60000;

std::wstring ModulePath() {
    wchar_t module[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module)));
    if (!length || length >= std::size(module)) return {};
    return module;
}

bool LaunchShell(const std::wstring& module, const std::wstring& arguments) {
    if (module.empty()) return false;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::wstring command = arguments;
    const auto directory = std::filesystem::path(module).parent_path();
    if (!CreateProcessW(module.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        directory.c_str(), &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
}  // namespace

bool StartRestartWatcher() {
    const auto module = ModulePath();
    if (module.empty()) return false;
    const auto arguments = L"\"" + module + L"\" --restart-after " +
        std::to_wstring(GetCurrentProcessId());
    return LaunchShell(module, arguments);
}

int WaitThenRestartShell(DWORD pid) {
    if (!pid || pid == GetCurrentProcessId()) return 1;
    const HANDLE shell = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (shell) {
        const DWORD waited = WaitForSingleObject(shell, ShellExitTimeoutMs);
        CloseHandle(shell);
        // Still running: starting a second instance would only hit the
        // single-instance check, so leave the original in charge.
        if (waited != WAIT_OBJECT_0) return 1;
    }
    const auto module = ModulePath();
    if (module.empty()) return 2;
    return LaunchShell(module, L"\"" + module + L"\"") ? 0 : 2;
}

}  // namespace sillune::platform::windows
