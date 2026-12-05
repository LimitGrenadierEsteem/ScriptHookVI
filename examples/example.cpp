#include "sunward_script_hook.h"

namespace {
const SunwardScriptHostV1* host = nullptr;
}

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() {
    return SUNWARD_SCRIPT_ABI;
}

extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(
    const SunwardScriptHostV1* api) {
    if (!api || api->abi != SUNWARD_SCRIPT_ABI || api->size < sizeof(*api)) {
        return SUNWARD_INVALID_ARGUMENT;
    }
    host = api;
    if (host->log) host->log(L"Script Hook VI SDK lifecycle example initialized");
    return SUNWARD_OK;
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double) {
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() {
    if (host && host->log) host->log(L"Script Hook VI SDK lifecycle example shutdown");
    host = nullptr;
}
