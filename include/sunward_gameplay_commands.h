#pragma once
#include "sunward_gameplay.h"
#ifdef __cplusplus
extern "C" {
#endif
#define SUNWARD_GAMEPLAY_COMMANDS_API_NAME L"sunward.gameplay_commands"
#define SUNWARD_GAMEPLAY_COMMAND_CAPACITY 128u
#define SUNWARD_GAMEPLAY_COMMANDS_PER_MODULE 16u
#define SUNWARD_GAMEPLAY_COMMAND_SET_POSITION 1u
#define SUNWARD_GAMEPLAY_COMMAND_SET_VELOCITY 2u
#define SUNWARD_GAMEPLAY_COMMAND_MASK_POSITION 1u
#define SUNWARD_GAMEPLAY_COMMAND_MASK_VELOCITY 2u
// Submission copies values; SUNWARD_OK means admitted, not executed.
typedef struct SunwardGameplayCommandV1 {
    uint32_t size, version, kind, reserved;
    SunwardEntityHandleV1 target;
    double x,y,z;
} SunwardGameplayCommandV1;
typedef struct SunwardGameplayCommandsApiV1 {
    SunwardApiHeaderV1 header;
    int32_t (__cdecl *submit)(void* module_context, const SunwardGameplayCommandV1*, uint64_t* ticket);
} SunwardGameplayCommandsApiV1;
#ifdef __cplusplus
}
#endif
