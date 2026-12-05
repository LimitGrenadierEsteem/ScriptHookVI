#include "sunward_script_hook.h"
#include <cstddef>
namespace { unsigned calls; }
extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi(){return 1;}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* host){
    if(!host || host->size < offsetof(SunwardScriptHostV1,get_stats)+sizeof(host->get_stats) || !host->get_stats)return 1;
    SunwardHookStatsV1 s{};
    if(host->get_stats(&s,sizeof(s))!=0 || s.version!=SUNWARD_HOOK_VERSION)return 1;
    calls=0;return 0;
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double){
    if(++calls==2)throw 7;
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown(){
#ifdef THROW_SHUTDOWN
    throw 9;
#endif
}
