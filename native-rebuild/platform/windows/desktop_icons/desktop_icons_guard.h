#pragma once

namespace sillune::platform::windows::desktop_icons_guard {

// 内部命令行开关。桌面图标被隐藏时由运行时拉起
// SilluneLauncher.exe（找不到启动器时退回 SilluneShell.exe 自身），
// 进程以该开关进入看守模式：等待父 Shell 结束，然后恢复桌面图标。
inline constexpr wchar_t Switch[] = L"--sillune-desktop-icons-guard";

// 命中看守模式时等待父进程结束、恢复桌面图标，并返回 true（exitCode 有效）。
// 未命中返回 false，调用方继续正常启动。
bool RunIfRequested(int& exitCode);

// Shell 侧持有的看守进程。仅在桌面图标确实由 Explorer 隐藏时启动，
// 因此测试进程里的私有桌面窗口不会触发它。
class Guard final {
public:
    Guard() = default;
    ~Guard();
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    // 启动看守；已在运行或启动失败时安全返回。
    void Ensure();
    // 主动结束看守：本进程已经恢复图标，不再需要外部兜底。
    void Stop();
private:
    void* process_ = nullptr;
};

}
