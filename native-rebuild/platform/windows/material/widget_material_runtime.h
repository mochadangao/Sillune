#pragma once
#include "platform/windows/material/material_api.h"
#include "platform/windows/material/glass_scope.h"

namespace sillune::platform::windows {
enum class WidgetMaterialState { Detached, Starting, Ready, TransparentFallback };
// Reusable per-window lease; GPU devices and WGC sessions are shared inside the DLL.
class WidgetMaterialRuntime final {
public:
    WidgetMaterialRuntime()=default;
    ~WidgetMaterialRuntime(){Detach();}
    WidgetMaterialRuntime(const WidgetMaterialRuntime&)=delete;
    WidgetMaterialRuntime& operator=(const WidgetMaterialRuntime&)=delete;
    bool Attach(const SilluneMaterialParameters&);
    bool Update(const SilluneMaterialParameters&);
    void Detach();
    WidgetMaterialState State() const;
    SilluneMaterialStatus Status() const;
    // The liquid glass settings of one scope (SilluneMaterialParameters::studioScope),
    // for the surfaces attached now and later. Null restores the defaults. Any thread.
    static void SetStudioSettings(uint32_t scope,const SilluneStudioSettings*);
private:
    HMODULE module_=nullptr;
    SilluneMaterialHandle handle_=0;
    SilluneMaterialUpdateFn update_=nullptr;
    SilluneMaterialDetachFn detach_=nullptr;
    SilluneMaterialInspectFn inspect_=nullptr;
    SilluneMaterialParameters parameters_{};
    DWORD loadError_=0;
    bool attempted_=false;
    mutable bool diagnosticSeen_=false;
    mutable SilluneMaterialStatus diagnosticPrevious_{};
    void RecordStatus(const SilluneMaterialStatus&) const;
};
}
