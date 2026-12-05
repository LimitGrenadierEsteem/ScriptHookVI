#pragma once
#include "sunward_script_hook.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SUNWARD_SERVICES_API_NAME L"sunward.services"
#define SUNWARD_ENTITY_API_NAME L"sunward.entity"
#define SUNWARD_PLAYER_API_NAME L"sunward.player"
#define SUNWARD_WORLD_API_NAME L"sunward.world"
#define SUNWARD_SCRIPT_VM_API_NAME L"sunward.script_vm"
#define SUNWARD_GAME_EVENTS_API_NAME L"sunward.game_events"
#define SUNWARD_SERVICE_CALL_DEPTH_LIMIT 16u

typedef struct SunwardApiHeaderV1 {
    uint32_t size, major, minor, reserved;
} SunwardApiHeaderV1;

typedef struct SunwardServiceVersionV2 {
    uint32_t major, minor;
} SunwardServiceVersionV2;

typedef int32_t (__cdecl *SunwardRegisterServiceV2Fn)(void* module_context,
    const wchar_t* name, SunwardServiceVersionV2 version,
    SunwardServiceFn callback, void* service_context);
typedef int32_t (__cdecl *SunwardCallServiceV2Fn)(void* module_context,
    const wchar_t* name, uint32_t required_major, uint32_t minimum_minor,
    const void* request, uint32_t request_size, void* response, uint32_t response_size,
    SunwardServiceVersionV2* actual_version);

// Query sunward.services, major 1, minor 0. Only the table is copied;
// all function pointers are host dispatchers, never plugin entry points.
// Tables may be cached for the owning module's lifetime. Calls require that
// module's active Init/Tick/task/service callback; shutdown permits outgoing
// calls to dependencies that are still active. Register only during Init.
// One provider per (name, major); minors must preserve the service's wire ABI.
// Legacy host.register_service/call_service use a separate opaque-version namespace.
typedef struct SunwardServicesApiV1 {
    SunwardApiHeaderV1 header;
    SunwardRegisterServiceV2Fn register_service;
    SunwardCallServiceV2Fn call_service;
} SunwardServicesApiV1;

// Entity/Player/World/Script VM/Game Events names are reserved. They return NOT_READY and their
// capabilities remain unset until a verified game adapter is available.
// No game addresses, object layouts, or native function signatures are defined here.

#ifdef __cplusplus
}
#endif
