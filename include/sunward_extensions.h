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
#define SUNWARD_RUNTIME_EVENTS_API_NAME L"sunward.runtime_events"
#define SUNWARD_CONSOLE_API_NAME L"sunward.console"
#define SUNWARD_FRAME_API_NAME L"sunward.frame"
#define SUNWARD_RUNTIME_SUBSCRIPTION_LIMIT 64u
#define SUNWARD_CONSOLE_COMMAND_LIMIT 64u
#define SUNWARD_CONSOLE_ARGUMENT_CAPACITY 513u
#define SUNWARD_CONSOLE_REPLY_CAPACITY 512u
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

// These events are observed Hook/runtime lifecycle facts, NOT title-native
// gameplay events. All callbacks execute on the Hook owner thread. A frame
// is an accepted Hook Tick, not a count of rendered or simulated frames.
enum SunwardRuntimeEventKind {
    SUNWARD_EVENT_SESSION_STARTED = 1u,
    SUNWARD_EVENT_FRAME_BEGIN = 2u,
    SUNWARD_EVENT_INPUT_CHANGED = 4u,
    SUNWARD_EVENT_SESSION_STOPPING = 8u,
    SUNWARD_EVENT_INPUT_SAMPLE = 16u,
    SUNWARD_EVENT_FRAME_END = 32u
};
#define SUNWARD_RUNTIME_EVENT_MASK_V1 15u
#define SUNWARD_RUNTIME_EVENT_MASK 63u
enum SunwardRuntimeInputState {
    SUNWARD_INPUT_NOT_OBSERVED = 0u,
    SUNWARD_INPUT_UNAVAILABLE = 1u,
    SUNWARD_INPUT_AVAILABLE = 2u
};
typedef struct SunwardRuntimeEventV1 {
    uint32_t size, version, kind, input_state;
    uint64_t frame, monotonic_ms;
    double delta_seconds;
} SunwardRuntimeEventV1;
typedef void (__cdecl *SunwardRuntimeEventFn)(void* context,
    const SunwardRuntimeEventV1* event);
typedef int32_t (__cdecl *SunwardSubscribeRuntimeEventsFn)(void* module_context,
    uint32_t mask, SunwardRuntimeEventFn callback, void* context);
typedef struct SunwardRuntimeEventsApiV1 {
    SunwardApiHeaderV1 header;
    SunwardSubscribeRuntimeEventsFn subscribe;
} SunwardRuntimeEventsApiV1;

// Query sunward.frame, 1.0, inside a Hook callback. All fields are owned
// copies captured once at Tick start. BEGIN precedes tasks/Tick, END follows
// ordinary plugin Tick callbacks. Nothing here is an entity/world pointer.
enum SunwardFramePhase {
    SUNWARD_FRAME_BEGIN = 1u,
    SUNWARD_FRAME_END = 2u
};
enum SunwardFrameFlag {
    SUNWARD_FRAME_NEW_INPUT_SAMPLE = 1u
};
typedef struct SunwardFrameContextV1 {
    uint32_t size, version, phase, flags;
    uint64_t frame, captured_monotonic_ms;
    double delta_seconds;
    SunwardInputHealthV1 input_health;
    SunwardInputSnapshotV1 input;
} SunwardFrameContextV1;
typedef int32_t (__cdecl *SunwardGetFrameContextFn)(void* module_context,
    SunwardFrameContextV1*, uint32_t);
typedef struct SunwardFrameApiV1 {
    SunwardApiHeaderV1 header;
    SunwardGetFrameContextFn get_frame;
} SunwardFrameApiV1;

// Register namespaced commands in Init. The callback runs on the owner
// thread on a later Tick, never on the UI worker. The reply is a bounded,
// NUL-terminated single line, copied by the host; all buffers are borrowed.
typedef int32_t (__cdecl *SunwardConsoleCommandFn)(void* context,
    const wchar_t* arguments, wchar_t* reply, uint32_t reply_capacity);
typedef int32_t (__cdecl *SunwardRegisterConsoleCommandFn)(void* module_context,
    const wchar_t* name, const wchar_t* description, SunwardConsoleCommandFn callback,
    void* context);
typedef struct SunwardConsoleApiV1 {
    SunwardApiHeaderV1 header;
    SunwardRegisterConsoleCommandFn register_command;
} SunwardConsoleApiV1;

// Entity/Player/World/Script VM/Game Events names are reserved. They return NOT_READY and their
// capabilities remain unset until a verified game adapter is available.
// No game addresses, object layouts, or native function signatures are defined here.

#ifdef __cplusplus
}
#endif
