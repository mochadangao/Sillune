#pragma once
#include "core/account/ports.h"
#include <windows.h>
namespace sillune::platform::windows::account {
std::optional<std::wstring> ChooseAvatarFile(HWND);
sillune::account::Avatar ReadAvatarFile(std::wstring_view, const sillune::account::Cancellation&);
}
