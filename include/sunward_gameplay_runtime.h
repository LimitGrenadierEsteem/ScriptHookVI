#pragma once
#include "sunward_gameplay.h"
#ifdef __cplusplus
extern "C" {
#endif
// Runtime producer contract. Publish a complete exposed-set snapshot on the
// Hook owner thread immediately before Tick, after original gameplay sampling.
// lifetime_id is a nonzero token, never a pointer; it must not be reused for a
// different object in the same world generation. Kind and coordinates are
// producer-defined until the title adapter establishes their semantics.
typedef struct SunwardRuntimeEntityV1 {
    uint64_t lifetime_id;
    uint32_t kind, reserved;
    double x, y, z;
} SunwardRuntimeEntityV1;
typedef struct SunwardGameplayPublicationV1 {
    uint32_t size, version, entity_count, reserved;
    uint64_t world_generation, player_lifetime_id;
    char build_blake3[65];
} SunwardGameplayPublicationV1;
// Input is copied synchronously. An invalid publication does not mutate an
// accepted snapshot. This is not a security sandbox for in-process ASIs.
SUNWARD_API int32_t __cdecl SunwardHookPublishGameplaySnapshot(
    const SunwardGameplayPublicationV1*, const SunwardRuntimeEntityV1*);
// Observation of published snapshots, NOT native creation/destruction events.
// Retirement means a handle left the exposed set or its generation expired.
typedef struct SunwardGameplayLifecycleStatsV1 {
    uint32_t size, version, active_entities, reserved;
    uint64_t publications, admitted, retained, retired, discontinuities;
    uint64_t generation, frame, world_generation;
} SunwardGameplayLifecycleStatsV1;
SUNWARD_API int32_t __cdecl SunwardHookGetGameplayLifecycleStats(SunwardGameplayLifecycleStatsV1*,uint32_t);
#ifdef __cplusplus
}
#endif
