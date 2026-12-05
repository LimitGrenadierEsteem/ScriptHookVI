#pragma once
#include "sunward_script_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SUNWARD_MONITOR_API_NAME L"sunward.monitor"
#define SUNWARD_MONITOR_SETTINGS_VERSION 1u

enum SunwardMonitorDetailLevel {
    SUNWARD_MONITOR_BASIC = 0,
    SUNWARD_MONITOR_STANDARD = 1,
    SUNWARD_MONITOR_DETAILED = 2
};
enum SunwardMonitorDockSide {
    SUNWARD_MONITOR_LEFT = 0,
    SUNWARD_MONITOR_RIGHT = 1
};

// ABI 1 optional interface. All fields are copied synchronously; callers keep
// no borrowed settings pointer in the host or runtime. Unknown values fail.
typedef struct SunwardMonitorSettingsV1 {
    uint32_t size, version, detail_level, dock_side;
} SunwardMonitorSettingsV1;

typedef int32_t (__cdecl *SunwardMonitorConfigureFn)(
    const SunwardMonitorSettingsV1* settings, uint32_t settings_size);
typedef int32_t (__cdecl *SunwardMonitorApplyFn)(void* module_context,
    const SunwardMonitorSettingsV1* settings, uint32_t settings_size);

// Query through host->query_api(module_context, SUNWARD_MONITOR_API_NAME,
// 1, 0, &table, sizeof(table)). Configure from an active host callback on the
// game thread. SUNWARD_UNSUPPORTED permits a legacy monitor_control fallback.
typedef struct SunwardMonitorApiV1 {
    uint32_t size, major, minor, reserved;
    SunwardMonitorApplyFn configure;
} SunwardMonitorApiV1;

// Optional runtime registration, before Initialize and outside DllMain.
// This does not change the existing monitor_control(0/1) contract.
SUNWARD_API int32_t __cdecl SunwardHookConfigureMonitorDisplay(
    SunwardMonitorConfigureFn configure);

#ifdef __cplusplus
}
#endif
