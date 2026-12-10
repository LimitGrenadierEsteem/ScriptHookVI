#pragma once
#include <stdint.h>
#include <wchar.h>
#ifdef SUNWARD_HOOK_EXPORTS
#define SUNWARD_API __declspec(dllexport)
#else
#define SUNWARD_API __declspec(dllimport)
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define SUNWARD_SCRIPT_ABI 1u
enum SunwardStatus {
    SUNWARD_OK = 0, SUNWARD_INVALID_ARGUMENT = 1, SUNWARD_WRONG_THREAD = 2,
    SUNWARD_BUSY = 3, SUNWARD_IO_ERROR = 4, SUNWARD_NOT_READY = 5,
    SUNWARD_INTERNAL_ERROR = 6, SUNWARD_UNSUPPORTED = 7
};
#define SUNWARD_HOOK_VERSION 0x00050500u
#define SUNWARD_HOOK_VERSION_TEXT L"0.5.5"
#define SUNWARD_MODULE_NAME_CAPACITY 260u
#define SUNWARD_TASK_QUEUE_CAPACITY 256u
#define SUNWARD_TASKS_PER_FRAME 32u
enum SunwardCapability {
    SUNWARD_CAP_GAME_THREAD = 1ull << 0,
    SUNWARD_CAP_TASK_QUEUE = 1ull << 1,
    SUNWARD_CAP_SERVICES = 1ull << 2,
    SUNWARD_CAP_MODULE_PROFILER = 1ull << 3,
    SUNWARD_CAP_EXTENSIONS = 1ull << 4,
    SUNWARD_CAP_SERVICES_V2 = 1ull << 5,
    SUNWARD_CAP_GAME_IDENTITY = 1ull << 6,
    SUNWARD_CAP_GAME_INTEGRATION = 1ull << 7,
    SUNWARD_CAP_TITLE_VERSION = 1ull << 8,
    SUNWARD_CAP_MODULE_DIAGNOSTICS = 1ull << 9,
    SUNWARD_CAP_RUNTIME_EVENTS = 1ull << 10,
    SUNWARD_CAP_CONSOLE_COMMANDS = 1ull << 11,
    SUNWARD_CAP_FRAME_CONTEXT = 1ull << 12,
    SUNWARD_CAP_ENTITY = 1ull << 16,
    SUNWARD_CAP_PLAYER = 1ull << 17,
    SUNWARD_CAP_WORLD = 1ull << 18,
    SUNWARD_CAP_INPUT = 1ull << 19,
    SUNWARD_CAP_SCRIPT_VM = 1ull << 20,
    SUNWARD_CAP_GAME_EVENTS = 1ull << 21
};
typedef void (__cdecl *SunwardTaskFn)(void* context);
typedef int32_t (__cdecl *SunwardServiceFn)(void* context, const void* request,
    uint32_t request_size, void* response, uint32_t response_size);
typedef int32_t (__cdecl *SunwardIsGameThreadFn)(void* module_context);
typedef int32_t (__cdecl *SunwardEnqueueTaskFn)(void* module_context,
    SunwardTaskFn callback, void* callback_context, uint32_t priority);
typedef int32_t (__cdecl *SunwardRegisterServiceFn)(void* module_context,
    const wchar_t* name, uint32_t version, SunwardServiceFn callback, void* service_context);
typedef int32_t (__cdecl *SunwardCallServiceFn)(void* module_context,
    const wchar_t* name, uint32_t min_version, const void* request, uint32_t request_size,
    void* response, uint32_t response_size, uint32_t* actual_version);
typedef struct SunwardInputPadV1 {
    uint32_t buttons;
    float left_trigger, right_trigger, left_x, left_y, right_x, right_y;
} SunwardInputPadV1;
typedef struct SunwardInputKeyV1 {
    uint32_t scan_code, code_point, virtual_key, flags;
} SunwardInputKeyV1;
typedef struct SunwardInputSnapshotV1 {
    uint32_t size, version, available, connected_pads, key_count, reserved;
    uint64_t timestamp_us;
    SunwardInputPadV1 pads[4];
    SunwardInputKeyV1 keys[64];
} SunwardInputSnapshotV1;
enum SunwardPadButton {
    SUNWARD_PAD_MENU = 0x0001, SUNWARD_PAD_VIEW = 0x0002,
    SUNWARD_PAD_A = 0x0004, SUNWARD_PAD_B = 0x0008,
    SUNWARD_PAD_X = 0x0010, SUNWARD_PAD_Y = 0x0020,
    SUNWARD_PAD_UP = 0x0040, SUNWARD_PAD_DOWN = 0x0080,
    SUNWARD_PAD_LEFT = 0x0100, SUNWARD_PAD_RIGHT = 0x0200,
    SUNWARD_PAD_LEFT_SHOULDER = 0x0400, SUNWARD_PAD_RIGHT_SHOULDER = 0x0800,
    SUNWARD_PAD_LEFT_STICK = 0x1000, SUNWARD_PAD_RIGHT_STICK = 0x2000
};

typedef int32_t (__cdecl *SunwardGetInputSnapshotFn)(void* module_context,
    SunwardInputSnapshotV1* out, uint32_t out_size);
// Copies a host-owned interface table. Call from an active host callback.
// Match the exact major and require a compatible minor; no cross-major fallback.
typedef int32_t (__cdecl *SunwardQueryApiFn)(void* module_context,
    const wchar_t* name, uint32_t major, uint32_t minimum_minor,
    void* out, uint32_t out_size);
enum SunwardModuleState {
    SUNWARD_MODULE_DISCOVERED = 0, SUNWARD_MODULE_LOAD_FAILED = 1,
    SUNWARD_MODULE_ABI_REJECTED = 2, SUNWARD_MODULE_INIT_FAILED = 3,
    SUNWARD_MODULE_ACTIVE = 4, SUNWARD_MODULE_TICK_DISABLED = 5,
    SUNWARD_MODULE_UNLOADED = 6, SUNWARD_MODULE_QUARANTINED = 7,
    SUNWARD_MODULE_DISABLED = 8, SUNWARD_MODULE_DEPENDENCY_FAILED = 9,
    SUNWARD_MODULE_GAME_VERSION_REJECTED = 10
};
typedef struct SunwardHookStatsV1 {
    uint32_t size, abi, version, discovered, loaded, rejected, tick_active, quarantined;
    uint64_t ticks, callbacks, callback_errors, tick_total_us, tick_max_us;
} SunwardHookStatsV1;
typedef struct SunwardHookStatsV2 {
    SunwardHookStatsV1 v1;
    uint64_t tasks_queued, tasks_executed, task_errors, services_called;
} SunwardHookStatsV2;
// V3 is a size-negotiated extension of the existing statistics export.
enum SunwardSessionFlag {
    SUNWARD_SESSION_ACTIVE = 1u,
    SUNWARD_SESSION_FRAME_OBSERVED = 2u,
    SUNWARD_SESSION_INPUT_OBSERVED = 4u,
    SUNWARD_SESSION_INPUT_AVAILABLE = 8u
};
#define SUNWARD_SESSION_AGE_UNKNOWN UINT64_MAX
typedef struct SunwardHookStatsV3 {
    SunwardHookStatsV2 v2;
    uint32_t session_flags, reserved;
    uint64_t session_uptime_ms, completed_ticks, input_publications;
    uint64_t last_tick_age_ms, last_input_age_ms;
} SunwardHookStatsV3;
// Aggregate input health: no key/button contents or device identifiers.
enum SunwardInputHealthFlag {
    SUNWARD_INPUT_HEALTH_PUBLISHED = 1u,
    SUNWARD_INPUT_HEALTH_AVAILABLE = 2u,
    SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED = 4u
};
typedef struct SunwardInputHealthV1 {
    uint32_t size, version, flags, connected_pads;
    uint32_t key_count, reserved;
    uint64_t publications, source_samples, source_timestamp_us;
    uint64_t publication_age_ms, source_observed_age_ms;
} SunwardInputHealthV1;
// V4 extends V3 without changing its layout or the existing export.
// source_observed_age_ms is time since Hook first saw the latest producer
// timestamp, NOT device latency or a comparison between different clocks.
typedef struct SunwardHookStatsV4 {
    SunwardHookStatsV3 v3;
    SunwardInputHealthV1 input;
} SunwardHookStatsV4;
typedef struct SunwardModuleInfoV1 {
    uint32_t size, state, win32_error;
    int32_t init_status;
    uint64_t load_us, ticks, tick_total_us, tick_max_us;
    wchar_t name[SUNWARD_MODULE_NAME_CAPACITY];
} SunwardModuleInfoV1;
typedef struct SunwardModuleInfoV2 {
    SunwardModuleInfoV1 v1;
    uint64_t task_calls, task_total_us, task_max_us, service_calls;
} SunwardModuleInfoV2;
enum SunwardModuleDiagnosticFlag {
    SUNWARD_MODULE_PE_VERSION_KNOWN = 1u,
    SUNWARD_MODULE_MANIFEST_PRESENT = 2u,
    SUNWARD_MODULE_COMPATIBILITY_DECLARED = 4u
};
// Read-only published record. No guest or plugin pointers.
typedef struct SunwardModuleDiagnosticsV1 {
    uint32_t size, version, flags, module_count;
    uint64_t generation, sample_age_ms;
    SunwardModuleInfoV2 info;
    uint16_t pe_file_version[4];
    wchar_t manifest_id[129], declared_version[129];
} SunwardModuleDiagnosticsV1;
typedef int32_t (__cdecl *SunwardGetModuleDiagnosticsFn)(uint32_t, SunwardModuleDiagnosticsV1*, uint32_t);
typedef int32_t (__cdecl *SunwardGetStatsFn)(SunwardHookStatsV1*, uint32_t);
typedef int32_t (__cdecl *SunwardMonitorControlFn)(uint32_t enabled);
// Legacy diagnostic identity of the selected outer EXE. VERSION_KNOWN here
// refers only to the outer EXE resource, NEVER to the running guest title version.
enum SunwardGameIdentityFlag {
    SUNWARD_GAME_EXE_EXISTS = 1u, SUNWARD_GAME_VERSION_KNOWN = 2u,
    SUNWARD_GAME_RUNTIME_PATH = 4u
};
#define SUNWARD_GAME_MACHINE_X64 0x8664u
typedef struct SunwardGameIdentityV1 {
    uint32_t size, version, flags, process_id, machine;
    uint16_t file_version[4], product_version[4];
    wchar_t executable[SUNWARD_MODULE_NAME_CAPACITY];
} SunwardGameIdentityV1;
typedef int32_t (__cdecl *SunwardGetGameIdentityFn)(SunwardGameIdentityV1*, uint32_t);

#define SUNWARD_GAME_INTEGRATION_VERSION 1u
enum SunwardGameIntegrationFlag {
    SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE = 1u << 0,
    SUNWARD_GAME_INTEGRATION_CODEVIEW_PRESENT = 1u << 1,
    SUNWARD_GAME_INTEGRATION_PC_PROFILE = 1u << 2,
    // Explicit isolated fixture session, not a production title profile.
    SUNWARD_GAME_INTEGRATION_SYNTHETIC_FIXTURE = 1u << 3
};
enum SunwardGameFeature {
    SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK = 1ull << 0,
    SUNWARD_GAME_FEATURE_INPUT_SNAPSHOT = 1ull << 1,
    SUNWARD_GAME_FEATURE_SCALEFORM_UI = 1ull << 2,
    SUNWARD_GAME_FEATURE_NATIVE_INPUT = 1ull << 3,
    SUNWARD_GAME_FEATURE_PROMPTS = 1ull << 4,
    SUNWARD_GAME_FEATURE_NATIVE_FRONTEND = 1ull << 5,
    SUNWARD_GAME_FEATURE_PC_MEMORY = 1ull << 6,
    SUNWARD_GAME_FEATURE_PC_GRAPHICS = 1ull << 7,
    SUNWARD_GAME_FEATURE_PC_DSP = 1ull << 8,
    SUNWARD_GAME_FEATURE_PC_STORAGE = 1ull << 9,
    SUNWARD_GAME_FEATURE_PC_OPUS = 1ull << 10,
    SUNWARD_GAME_FEATURE_PC_AUDIO = 1ull << 11,
    SUNWARD_GAME_FEATURE_PC_TEXTURE = 1ull << 12,
    SUNWARD_GAME_FEATURE_PC_BVH = 1ull << 13,
    SUNWARD_GAME_FEATURE_PC_FIDELITYFX = 1ull << 14,
    SUNWARD_GAME_FEATURE_PC_VIDEO = 1ull << 15,
    SUNWARD_GAME_FEATURE_HTTP = 1ull << 16,
    SUNWARD_GAME_FEATURE_GAMEINPUT = 1ull << 17,
    SUNWARD_GAME_FEATURE_PC_ALLOCATION_HOOKS = 1ull << 18
};
enum SunwardGameExportFlag {
    SUNWARD_GAME_EXPORT_PC_ALLOCATION_HOOKS = 1u << 0
};
// Snapshot supplied by Scarlett after guest PE mapping and import binding.
// Import provenance is reported separately for the main image and mapped title DLLs.
typedef struct SunwardGameIntegrationV1 {
    uint32_t size, version, flags, machine;
    uint64_t features, image_base;
    uint32_t image_size, entry_rva;
    uint32_t import_modules, imports_total, imports_hle, imports_host, imports_title, imports_missing;
    uint32_t dependency_modules, dependency_imports_total;
    uint32_t dependency_imports_hle, dependency_imports_host, dependency_imports_title, dependency_imports_missing;
    uint32_t export_count, export_flags, delay_import_count, tls_callback_count;
    char build_blake3[65];
    char codeview_key[48];
} SunwardGameIntegrationV1;
typedef int32_t (__cdecl *SunwardGetGameIntegrationFn)(SunwardGameIntegrationV1*, uint32_t);

// Running title identity; independent of the wrapper/engine VERSIONINFO.
// A numeric package version is available only for an exact, documented guest
// build match observed at the runtime's ORIGIN frame callback.
enum SunwardTitleVersionFlag {
    SUNWARD_TITLE_BUILD_KNOWN = 1u,
    SUNWARD_TITLE_RUNNING_OBSERVED = 2u,
    SUNWARD_TITLE_PACKAGE_VERSION_KNOWN = 4u
};
enum SunwardTitleVersionSource {
    SUNWARD_TITLE_VERSION_UNKNOWN = 0u,
    SUNWARD_TITLE_VERSION_PACKAGE_CATALOG = 1u
};
typedef struct SunwardTitleVersionV1 {
    uint32_t size, version, flags, source;
    uint16_t package_version[4];
    char build_blake3[65];
} SunwardTitleVersionV1;
typedef int32_t (__cdecl *SunwardGetTitleVersionFn)(SunwardTitleVersionV1*, uint32_t);

typedef struct SunwardScriptHostV1 {
    uint32_t size;
    uint32_t abi;
    void (__cdecl *log)(const wchar_t* message);
    // Optional ABI 1 extension; check size and non-null before use.
    SunwardMonitorControlFn monitor_control;
    // Optional extension. Readable from callbacks and worker threads.
    SunwardGetStatsFn get_stats;
    // ABI 1 size-gated extension. Older modules may ignore these tail fields.
    void* module_context;
    uint64_t capabilities;
    SunwardIsGameThreadFn is_game_thread;
    SunwardEnqueueTaskFn enqueue_task;
    SunwardRegisterServiceFn register_service;
    SunwardCallServiceFn call_service;
    SunwardGetInputSnapshotFn get_input_snapshot;
    // Future features are queried through this size-gated, stable extension point.
    SunwardQueryApiFn query_api;
    // Optional ABI-1 tail: read-only snapshot, valid during host lifecycle.
    SunwardGetGameIdentityFn get_game_identity;
    // Optional ABI-1 tail: verified guest PE/import and runtime adapter snapshot.
    SunwardGetGameIntegrationFn get_game_integration;
    // Optional ABI-1 tail: title package version matched to the running guest.
    SunwardGetTitleVersionFn get_title_version;
    // Optional ABI-1 tail: read-only, worker-safe module snapshots.
    SunwardGetModuleDiagnosticsFn get_module_diagnostics;
} SunwardScriptHostV1;
typedef uint32_t (__cdecl *SunwardScriptAbiFn)(void);
typedef int32_t (__cdecl *SunwardScriptInitFn)(const SunwardScriptHostV1*);
typedef void (__cdecl *SunwardScriptTickFn)(double delta_seconds);
typedef void (__cdecl *SunwardScriptShutdownFn)(void);
// Initialize immediately after LoadLibrary, outside DllMain.
// game_directory must be absolute; callbacks execute on the calling thread.
SUNWARD_API uint32_t __cdecl SunwardHookAbi(void);
SUNWARD_API uint32_t __cdecl SunwardHookVersion(void);
SUNWARD_API int32_t __cdecl SunwardHookPublishInput(const SunwardInputSnapshotV1* snapshot);
SUNWARD_API int32_t __cdecl SunwardHookGetGameIdentity(SunwardGameIdentityV1* out, uint32_t out_size);
SUNWARD_API int32_t __cdecl SunwardHookGetGameIntegration(SunwardGameIntegrationV1* out, uint32_t out_size);
SUNWARD_API int32_t __cdecl SunwardHookGetTitleVersion(SunwardTitleVersionV1* out, uint32_t out_size);
SUNWARD_API int32_t __cdecl SunwardHookGetStats(SunwardHookStatsV1* out, uint32_t out_size);
SUNWARD_API int32_t __cdecl SunwardHookGetModuleInfo(uint32_t index, SunwardModuleInfoV1* out, uint32_t out_size);
SUNWARD_API int32_t __cdecl SunwardHookGetModuleDiagnostics(uint32_t index, SunwardModuleDiagnosticsV1* out, uint32_t out_size);
// Optional ABI-1 extension. The in-process runtime calls this before Init
// with the exact selected game EXE, not its own runtime executable. Without
// this export/call the Hook falls back to <game_directory>/GTA6.exe.
// Returns BUSY after Init; the path is validated as an ordinary .exe file.
SUNWARD_API int32_t __cdecl SunwardHookConfigureGameExecutable(const wchar_t* exe_path);
// Optional ABI-1 extension. Call before Initialize with the runtime's verified
// guest PE identity, import-binding provenance and adapters that passed their guards.
// Passing nullptr clears the report. This diagnostic snapshot is not a guest call table.
SUNWARD_API int32_t __cdecl SunwardHookConfigureGameIntegration(const SunwardGameIntegrationV1* info);
SUNWARD_API int32_t __cdecl SunwardHookConfigureMonitor(SunwardMonitorControlFn control);
SUNWARD_API int32_t __cdecl SunwardHookInitialize(const wchar_t* game_directory);
SUNWARD_API int32_t __cdecl SunwardHookTick(double delta_seconds);
SUNWARD_API int32_t __cdecl SunwardHookShutdown(void);
SUNWARD_API uint32_t __cdecl SunwardHookLoadedCount(void);
#ifdef __cplusplus
}
#endif
