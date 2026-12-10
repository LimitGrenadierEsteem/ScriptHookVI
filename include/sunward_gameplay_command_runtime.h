#pragma once
#include "sunward_gameplay_commands.h"
#ifdef __cplusplus
extern "C" {
#endif
// Runtime-only contract. Arm only after publishing the next frame snapshot,
// and only when a verified native adapter can execute in a safe phase.
// The Hook owner thread alone is NOT evidence of a safe gameplay phase.
typedef struct SunwardGameplayCommandAdmissionV1 {
    uint32_t size, version, supported_mask, reserved;
    uint64_t world_generation;
    char build_blake3[65];
} SunwardGameplayCommandAdmissionV1;
typedef struct SunwardRuntimeGameplayCommandV1 {
    uint32_t size, version, kind, reserved;
    uint64_t ticket, world_generation, lifetime_id, frame;
    double x,y,z;
} SunwardRuntimeGameplayCommandV1;
typedef struct SunwardGameplayDrainV1 {
    uint32_t size, version, executed, rejected, failed, reserved;
} SunwardGameplayDrainV1;
// The adapter MUST independently revalidate the lifetime token, world, ABI,
// coordinate semantics and native safe point before changing anything.
// This callback is borrowed only for the duration of a synchronous drain.
// No ASI callback, plugin pointer or native object address crosses this API.
typedef int32_t (__cdecl *SunwardRuntimeGameplayExecuteFn)(
    void* runtime_context, const SunwardRuntimeGameplayCommandV1*);
SUNWARD_API int32_t __cdecl SunwardHookArmGameplayCommands(
    const SunwardGameplayCommandAdmissionV1*);
SUNWARD_API int32_t __cdecl SunwardHookDrainGameplayCommands(
    SunwardRuntimeGameplayExecuteFn, void*, SunwardGameplayDrainV1*, uint32_t);
#ifdef __cplusplus
}
#endif
