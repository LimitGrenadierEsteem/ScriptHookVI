#pragma once
#include "sunward_extensions.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SUNWARD_GAMEPLAY_MAX_ENTITIES 4096u

// Script-facing values, never game addresses or borrowed object pointers.
typedef struct SunwardEntityHandleV1 {
    uint64_t generation, id;
} SunwardEntityHandleV1;
typedef struct SunwardEntitySnapshotV1 {
    uint32_t size, version;
    SunwardEntityHandleV1 handle;
    uint32_t kind, reserved;
    double x, y, z;
} SunwardEntitySnapshotV1;
typedef struct SunwardWorldSnapshotV1 {
    uint32_t size, version, entity_count, reserved;
    uint64_t generation, frame;
} SunwardWorldSnapshotV1;

typedef struct SunwardEntityApiV1 {
    SunwardApiHeaderV1 header;
    int32_t (__cdecl *read)(void*, SunwardEntityHandleV1, SunwardEntitySnapshotV1*, uint32_t);
} SunwardEntityApiV1;
typedef struct SunwardPlayerApiV1 {
    SunwardApiHeaderV1 header;
    int32_t (__cdecl *read_local)(void*, SunwardEntitySnapshotV1*, uint32_t);
} SunwardPlayerApiV1;
typedef struct SunwardWorldApiV1 {
    SunwardApiHeaderV1 header;
    int32_t (__cdecl *read)(void*, SunwardWorldSnapshotV1*, uint32_t);
    int32_t (__cdecl *entity_at)(void*, uint32_t, SunwardEntitySnapshotV1*, uint32_t);
} SunwardWorldApiV1;

#ifdef __cplusplus
}
#endif
