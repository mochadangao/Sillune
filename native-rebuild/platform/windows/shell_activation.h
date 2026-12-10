#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace sillune::platform::windows {
enum class ShellLaunchKind { Interactive, TrayOnly, RestartAfter, Invalid };
struct ShellLaunch {
    ShellLaunchKind kind = ShellLaunchKind::Invalid;
    // Only set for RestartAfter: the process whose exit the watcher waits for.
    DWORD restartPid = 0;
};
ShellLaunch ParseShellLaunch(const std::vector<std::wstring>& arguments);
ShellLaunch CurrentShellLaunch();
}
