#pragma once

namespace sillune::platform::windows::desktop_icons_recovery {

// 让 Explorer 重新显示所有桌面图标列表（SHELLDLL_DefView\SysListView32）。
//
// 图标的隐藏状态保存在 Explorer 进程里，Shell 一旦崩溃或被强制结束，
// 自身就无法再恢复；因此由看守进程（desktop_icons_guard）和安装器的
// 关闭工具在 Shell 之外调用本函数。调用是幂等的：图标已可见时无副作用。
void ShowDesktopIconLists();

// 是否还有 Sillune/Lume Shell 在运行（不区分安装目录）。
//
// 图标的隐藏状态属于当时运行的那份 Shell；如果还有别的实例在运行，
// 外部恢复会让它的图标状态与自身记录不一致，因此安装器在恢复前先确认。
bool HasRunningSilluneShell();

}
