// Test-only material ABI fixture. Build into an isolated test directory; never
// stage this DLL beside the production shell or into the installer payload.
#include "platform/windows/material/material_api.h"
#include <map>

namespace {
struct Material {HWND owner;SilluneMaterialStatus status;};
std::map<SilluneMaterialHandle,Material> materials;
SilluneMaterialHandle nextHandle=1;
}
extern "C" __declspec(dllexport) SilluneMaterialHandle __cdecl SilluneMaterialAttach(const SilluneMaterialParameters* parameters){
    if(!parameters||parameters->size!=sizeof(*parameters)||!IsWindow(parameters->owner))return 0;
    const auto handle=nextHandle++;
    SilluneMaterialStatus status{};status.size=sizeof(status);
    materials.emplace(handle,Material{parameters->owner,status});
    return handle;
}
extern "C" __declspec(dllexport) int __cdecl SilluneMaterialUpdate(SilluneMaterialHandle handle,const SilluneMaterialParameters* parameters){
    const auto found=materials.find(handle);
    return found!=materials.end()&&parameters&&parameters->owner==found->second.owner;
}
extern "C" __declspec(dllexport) void __cdecl SilluneMaterialDetach(SilluneMaterialHandle handle){
    materials.erase(handle);
}
extern "C" __declspec(dllexport) int __cdecl SilluneMaterialInspect(SilluneMaterialHandle handle,SilluneMaterialStatus* status){
    const auto found=materials.find(handle);
    if(found==materials.end()||!status||status->size!=sizeof(*status))return 0;
    *status=found->second.status;return 1;
}
extern "C" __declspec(dllexport) int __cdecl SilluneMaterialStatistics(SilluneMaterialStatisticsData* result){
    if(!result||result->size!=sizeof(*result))return 0;
    result->users=static_cast<uint32_t>(materials.size());result->devices=0;result->captures=0;return 1;
}
extern "C" __declspec(dllexport) int __cdecl SilluneOrganizerMaterialFixtureSetStatus(HWND owner,const SilluneMaterialStatus* status){
    if(!status||status->size!=sizeof(*status))return 0;
    for(auto& entry:materials)if(entry.second.owner==owner){
        entry.second.status=*status;
        return PostMessageW(owner,SilluneMaterialStatusChangedMessage,0,0)!=FALSE;
    }
    return 0;
}
