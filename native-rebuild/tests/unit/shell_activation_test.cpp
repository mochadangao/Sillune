#include "platform/windows/shell_activation.h"
#include <iostream>
#include <string>
#include <vector>

namespace {
bool passed = true;
void Check(bool value, const char* name) {
    if (!value) { passed = false; std::cerr << "FAIL: " << name << '\n'; }
}
}

int main() {
    using namespace sillune::platform::windows;
    Check(ParseShellLaunch({}).kind == ShellLaunchKind::Interactive, "empty launch opens manager");
    Check(ParseShellLaunch({L"--tray-only"}).kind == ShellLaunchKind::TrayOnly, "native startup remains hidden");
    Check(ParseShellLaunch({L"-tray-only"}).kind == ShellLaunchKind::TrayOnly, "legacy startup spelling");
    Check(ParseShellLaunch({L"lume://login?code=test"}).kind == ShellLaunchKind::Invalid,
        "protocol activations are no longer accepted");
    Check(ParseShellLaunch({L"--login-callback", L"lume://login?code=test"}).kind == ShellLaunchKind::Invalid,
        "retired login callback switch is rejected");
    Check(ParseShellLaunch({L"--tray-only", L"--restart-after", L"12"}).kind == ShellLaunchKind::Invalid,
        "ambiguous modes rejected");
    const auto restart = ParseShellLaunch({L"--restart-after", L"1234"});
    Check(restart.kind == ShellLaunchKind::RestartAfter && restart.restartPid == 1234,
        "restart watcher target is parsed");
    for (const auto& invalidPid : std::vector<std::wstring>{L"", L"0", L"12a", L"-1", L" 12", L"12 ",
        L"4294967296", std::wstring(11, L'9'), std::wstring(L"12\0", 3)}) {
        Check(ParseShellLaunch({L"--restart-after", invalidPid}).kind == ShellLaunchKind::Invalid,
            "malformed restart target rejected");
    }
    Check(ParseShellLaunch({L"--restart-after"}).kind == ShellLaunchKind::Invalid, "missing restart target rejected");
    Check(ParseShellLaunch({L"--restart-after", L"12", L"extra"}).kind == ShellLaunchKind::Invalid,
        "extra restart arguments rejected");
    Check(ParseShellLaunch({L"--restart-after", L"12", L"--tray-only"}).kind == ShellLaunchKind::Invalid,
        "restart watcher cannot combine modes");
    return passed ? 0 : 1;
}
