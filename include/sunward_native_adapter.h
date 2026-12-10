#pragma once
#include "sunward_gameplay_command_runtime.h"
#ifdef __cplusplus
extern "C" {
#endif
// Runtime attestation, not automatic discovery or proof of native ABI.
#define SUNWARD_ADAPTER_SOURCE_SYNTHETIC 1u
#define SUNWARD_ADAPTER_SOURCE_NATIVE 2u
#define SUNWARD_ADAPTER_EVIDENCE_LAYOUT 1u
#define SUNWARD_ADAPTER_EVIDENCE_INCARNATION 2u
#define SUNWARD_ADAPTER_EVIDENCE_LIFETIME 4u
#define SUNWARD_ADAPTER_EVIDENCE_PLAYER 8u
#define SUNWARD_ADAPTER_EVIDENCE_WORLD 16u
#define SUNWARD_ADAPTER_EVIDENCE_READ_PHASE 32u
#define SUNWARD_ADAPTER_EVIDENCE_WRITE_ABI 64u
#define SUNWARD_ADAPTER_EVIDENCE_WRITE_PHASE 128u
#define SUNWARD_ADAPTER_READ_EVIDENCE 63u
#define SUNWARD_ADAPTER_WRITE_EVIDENCE 255u
typedef struct SunwardNativeAdapterV1 {
    uint32_t size, version, source, evidence;
    uint32_t supported_commands, revision, reserved0, reserved1;
    char build_blake3[65];
    char evidence_sha256[65];
} SunwardNativeAdapterV1;
// Register once per initialized session, before the first Tick/snapshot.
// No addresses or executable callbacks are retained by the registration.
// Native evidence must be reviewed independently by the runtime owner.
// V0.5.3 admits only explicitly marked synthetic fixture sessions. Native
// registration remains disabled until a reviewed production profile exists.
SUNWARD_API int32_t __cdecl SunwardHookRegisterNativeAdapter(const SunwardNativeAdapterV1*);
SUNWARD_API int32_t __cdecl SunwardHookGetNativeAdapter(SunwardNativeAdapterV1*, uint32_t);
#ifdef __cplusplus
}
#endif
