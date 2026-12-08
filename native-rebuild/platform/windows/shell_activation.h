#pragma once
#include <windows.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sillune::platform::windows {
enum class ShellLaunchKind { Interactive, TrayOnly, LoginCallback, RestartAfter, Invalid };
struct ShellLaunch {
    ShellLaunchKind kind = ShellLaunchKind::Invalid;
    std::wstring callback;
    // Only set for RestartAfter: the process whose exit the watcher waits for.
    DWORD restartPid = 0;
};
inline constexpr ULONG_PTR LoginActivationTag = 0x4c554d31;
bool IsLoginActivationUri(std::wstring_view value) noexcept;
ShellLaunch ParseShellLaunch(const std::vector<std::wstring>& arguments);
ShellLaunch CurrentShellLaunch();
std::optional<std::wstring> DecodeLoginActivation(const COPYDATASTRUCT& data);
bool ForwardLoginActivation(HWND target, std::wstring_view uri);
}
