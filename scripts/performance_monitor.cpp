#include "sunward_script_hook.h"
#include "monitor/monitor_module.h"
#include "monitor/monitor_ini_io.h"

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() {
    return SUNWARD_SCRIPT_ABI;
}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* host) {
    return sunward::performance_monitor::initialize(host,
        sunward::performance_monitor::ini::adjacent_path());
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() {
    sunward::performance_monitor::shutdown();
}
