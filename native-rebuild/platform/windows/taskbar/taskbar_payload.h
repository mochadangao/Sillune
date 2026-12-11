#pragma once
#include "core/taskbar/taskbar_state.h"
#include <atomic>
#include <filesystem>

namespace sillune::platform::windows {
// The pinned core's status channel is an external ABI. The verified binaries
// accept exactly these pre-rename tokens; passing a renamed argument makes the
// core start normally but never publish a report, which used to surface as a
// 42-second XAML attach timeout. Change a token only together with a rebuilt
// core, a new pinned manifest and the fixtures that exercise the protocol.
inline constexpr wchar_t TaskbarCoreStatusFileArgument[] = L"--lume-status-file";
inline constexpr wchar_t TaskbarCoreStatusProbeArgument[] = L"--lume-status-probe";
struct TaskbarPaths {
    std::string stateFile;
    std::filesystem::path payloadRoot;
    std::filesystem::path cacheRoot;
    // Wallpaper repository root. The taskbar framework appx packages are not
    // shipped in the installer; when the machine lacks them they are read from
    // <packageSource>/static/package. Empty keeps the descriptor's public URL.
    std::string packageSource;
    // Production hosts opt in explicitly. Verification hosts leave this false
    // and inject an isolated PortFactory if they need functional tests.
    bool allowSystemEffects = false;
};
// Verifies a pinned manifest and every selected architecture dependency before
// returning the executable path. Writes only inside the explicit cache root.
// A release payload omits the two framework appx files: `frameworksOptional`
// permits that, and `frameworksSource` names the verified directory those two
// files are staged from (installed frameworks leave both empty).
taskbar::Error StageTaskbarPayload(const TaskbarPaths&, bool arm64,
                                  const std::atomic_bool& cancel,
                                  std::filesystem::path& executable,
                                  const std::filesystem::path& frameworksSource = {},
                                  bool skipFrameworks = false);
taskbar::Error VerifyTaskbarPayload(const std::filesystem::path&, bool arm64,
                                    bool frameworksOptional = false);
}  // namespace sillune::platform::windows
