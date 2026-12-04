#pragma once
#include "core/account/ports.h"
#include <windows.h>
namespace sillune::platform::windows::account {
bool MayRetryDirect(DWORD error) noexcept;
class WinHttpTransport final : public sillune::account::ITransport {
public:
    sillune::account::HttpResponse Send(const sillune::account::HttpRequest&, const sillune::account::Cancellation&) override;
};
}
