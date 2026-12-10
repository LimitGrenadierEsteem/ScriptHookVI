# Script Hook VI 0.5.7 (ABI 1)

> **Version 0.5.7 (development).** Windows x64 Release DLL built; CTest 30 passed, 1 skipped, 0 failed. Explicit --extra-library selection restored live activation: 0.5.7 initialization, first ORIGIN, first Tick, input and loader/Hook report consistency confirmed (PID 15108). Session subsequently ended with DEVICE_HUNG; native gameplay ABI remains unverified. Evidence parser: 5 tests passed. Local evidence: build/live-acceptance/20261210T203322Z.
>
> **Previous version 0.5.6 (development).** Windows x64 Release DLL built; CTest: 30 passed, 1 skipped, 0 failed. Instrumented Scarlett debug executable built. Two bounded live attempts (0.5.5 and 0.5.6) resolved title imports but did not produce fresh Hook initialization or ORIGIN observations. Production native gameplay remains unverified. Local evidence: build/live-acceptance/20261210T202209Z and 20261210T202756Z.
>
> **Previous version 0.5.5 (development).** Windows x64 Release DLL built; CTest: 30 passed, 1 skipped, 0 failed. Runtime ORIGIN observation and integration-report consistency diagnostics implemented in the separate engine checkout. Cargo check and 2 isolated Rust observation tests passed. Live execution with the new Runtime is not yet verified; original gameplay admission remains disabled.
>
> **Previous version 0.5.4 (development).** Windows x64 Release DLL built; CTest: 30 passed, 1 skipped (Developer Console keyboard), 0 failed. Build-pinned profile registry and exposed-handle lifecycle diagnostics added. No production native gameplay profile is approved.
>
> **Previous version 0.5.3 (development).** Windows x64 Release DLL built; native adapter registration and evidence gating added. Production adapter admission remains disabled pending independent title ABI verification. Only explicitly marked synthetic fixture sessions may register an adapter. Full regression after admission hardening: 30 passed, 1 skipped (Developer Console keyboard), 0 failed.
>
> **Previous version 0.5.2 (development).** Windows x64 Release DLL built; CTest: 30 passed, 1 skipped (Developer Console keyboard), 0 failed. Gameplay commands are validated with a synthetic runtime adapter; original title gameplay ABI and live execution remain unverified.
>
> **Previous version 0.4.15.** Windows x64 Release build: all 30 CTest checks passed. The installed SDK package independently built and loaded both the standalone example and the example extracted from the quickstart guide. The preceding 0.4.14 session confirmed Hook initialization, game version, GameInput and Tick. Version 0.4.15 is built and tested in isolation; a fresh game-session check remains pending. Private gameplay interfaces remain unverified. The separate runtime and game are not distributed here.

This independent checkout contains the ScriptHook host, SDK, plugins, examples and test sources. It does not contain game binaries, game assets, proprietary PDBs, build artifacts, credentials, or internal runtime research/validation records. The host runtime must provide the documented callback bridge.

### Standalone build prerequisites

Windows x64, MSVC 2022, Windows SDK, CMake 3.25+, and the CMake package nlohmann_json (3.11+). Set CMAKE_PREFIX_PATH or the vcpkg CMake toolchain to locate that package.


Formerly Sunward Script Hook. Existing ABI 1 exports, SDK identifiers, backend ID and environment variables remain unchanged. `ScriptHookVI.dll` is the sole supported Hook DLL filename. Only the canonical filename activates the Hook lifecycle; legacy aliases are not recognized as Hook installations.

Copyright (C) 2026 Kayla's Systems.

Windows x64, C++17. Native extension host for the local offline Sunward runtime.

## In-process game attachment and version logging

When the Sunward launcher starts game execution, it selects the
optional `<game>/extra/ScriptHookVI.dll` and the native runtime loads
it **inside the game execution context**, not via an external remote-process
injector. The runtime supplies the exact selected game EXE through the
optional ABI-1 `SunwardHookConfigureGameExecutable` export immediately before
`SunwardHookInitialize`. Existing runtimes can still load the Hook: it falls
back to `<game>/GTA6.exe` if the registration is unavailable.

On successful initialization `<game>/ScriptHookVI.log` records:
the Hook/ABI version, game executable name, Windows PE `FileVersion` and
`ProductVersion`, and whether the VERSIONINFO resource was available.
An absent/invalid resource is labeled **unavailable**, not invented.
These fields are file metadata, not an authenticated game-release identity.
No game binary is modified by this mechanism.

## Sunward SDK: shared utilities

The public **Sunward SDK** is the reusable **Sunward::SDK** CMake library. Include `<sunward/sdk/sdk.h>` for
the checked Host API, module-local INI helpers and reusable visibility/reveal
state machines. Both controls are header-only and UI-framework independent.

The ABI remains **1**; old ASIs remain compatible. The new
`sunward::sdk::VisibilityToggle` only toggles on a fresh foreground key press;
`sunward::sdk::RevealAnimation` implements reversible smoothstep transitions
using caller-supplied monotonic milliseconds. Plugins own their overlay window
and renderer. No global keyboard hooks are installed by these controls.

Quick setup:

    find_package(SunwardSDK 0.5.7 CONFIG REQUIRED)
    sunward_add_plugin(MyASI SOURCES plugin.cpp)

Include <sunward/sdk/sdk.h> and use SUNWARD_SDK_PLUGIN or
SUNWARD_SDK_TICK_PLUGIN to generate the existing ABI-1 exports.
Start with the [quickstart and API map](docs/quickstart.md).
Read the full [SDK developer guide](docs/sdk.md) for lower-level contracts.
Buildable example: [sdk_plugin.cpp](examples/sdk_plugin.cpp).
Release verification: validation-0.4.5.md (internal record).
Copyable configuration: [ScriptHookVI.ini.example](ScriptHookVI.ini.example).

## Lifecycle

Initialize with the absolute game directory outside DllMain. The loader creates
scripts/ and discovers ordinary top-level .asi files in sorted order. Each
candidate has its own diagnostic record (including rejected files). Reparse
point entries are skipped; this is not a security boundary against concurrent
filesystem changes. Only trusted, locally installed native modules belong here.

Required exports: SunwardScriptAbi, SunwardScriptInit, SunwardScriptShutdown.
Optional: SunwardScriptTick. Initialize, tick, and shutdown are called on the
same owner thread. Shutdown is in reverse load order.

After successful initialization, the Hook DLL displays a non-interactive status
card in the lower-left of the game's client area. It shows `SCRIPT HOOK VI`, the
real packed Hook version and ABI, the number of loaded ASI modules, and the
separate number of active Tick handlers. A healthy session shows
`v0.4.5 | ABI 1 | LOADED` and `Loaded 2 ASI | Tick-active 1`. Rejected modules,
quarantine or callback/task errors switch the indicator to amber and `CHECK LOG`.
Warnings include their diagnostic counters even when Detailed is disabled.
Unavailable or incompatible statistics show `STATUS UNAVAILABLE` and
`Waiting for host statistics`, without inventing zero counts.

The footer displays the configured visibility shortcut, by default
`F3  HIDE / SHOW`. Press the selected key while the actual game window has focus
to hide or show the card. Holding it produces only one toggle. Pressing it in
another application, then returning while still holding it, does not toggle
the card. The shortcut keeps working while the card is hidden. The choice lasts
for the current Hook session and survives overlay worker recovery; a new
initialization uses `StartVisible` from the configuration (shown by default).

Appearance and dismissal use an upward reveal/collapse anchored to the same
bottom-left corner. The default full transition is 200 ms; `AnimationDurationMs`
configures its duration, including 0 for instant switching. Smoothstep easing
and an opacity transition soften the movement. Pressing the shortcut again
during a transition reverses it from the current position. Losing foreground
eligibility or minimizing the game hides the card immediately; eligible
reappearance reveals it again if the user left it visible.

The new activity row displays detected ASIs and cumulative tasks executed/queued
plus service calls. `ShowActivity=0` hides this row; older V1 hosts use Tick
and callback totals instead. These counts are not FPS or live queue depth.
`Detailed=1` keeps the warning/error row visible even when healthy.

`AnimationMode=fade` fades a stationary card; `unfold` remains the default.
Both modes preserve the rounded alpha silhouette, support reversals and never
stop loaded ASIs.

The card uses a premultiplied BGRA surface and per-pixel alpha. Pixels outside
the rounded silhouette are fully transparent, including the newly exposed top
corners in intermediate animation frames. Rounded contours and text are
antialiased and clipped to the silhouette; there is no rectangular backdrop or
color-key fringe. Rendering uses the system GDI+ library. The normal card is
340 x 116 logical pixels with activity, or 340 x 134 with diagnostics. Its size, corner radius,
text and default 12-pixel inset scale with the game's window DPI. The overlay
changes only its worker thread's DPI context, not the game's DPI policy.

The anchor remains the Runtime's confirmed game-window classes
(`sgaWindowClass` or `ScarlettPort`). Opening a developer console or another ASI
tool does not move it. The card hides if the game is minimized, the client is
too small, or another process owns the foreground. It is click-through, never
activates itself, and stops synchronously before ASI shutdown. Its worker
recovers after an unexpected exit; the healthy Tick path uses a throttled
health check. Statistics refresh at most once per second. Text is rasterized
only when visible data or DPI changes. The animation presents cropped cached
pixels at approximately 16 ms intervals only while a transition is active;
idle input polling is 25 ms and placement remains throttled to 150 ms. No
statistics polling, GDI rendering or configuration reading is added to each
game Tick.

### Overlay settings

After the first successful Hook initialization, `ScriptHookVI.ini` is created
beside the loaded DLL, normally `<game>/extra/ScriptHookVI.ini`. It contains
commented defaults and can be edited directly. An existing adjacent INI is
preserved byte-for-byte, including comments and custom sections. If the adjacent
file is missing and a legacy `<game>/ScriptHookVI.ini` exists, its supported
effective values seed the new configuration; the legacy file is preserved.
See [the example](ScriptHookVI.ini.example).

Settings are read once during Hook initialization; restart the game after
editing them. The file is created by successful host initialization, not by
ABI/version queries or `DllMain`. A failure to create/read the file is nonfatal.
Missing, unreadable or oversized files use defaults; invalid values fall back
independently. Configuration is resolved from the loaded Hook DLL, never from
an arbitrary current working directory.

```ini
[Overlay]
Enabled=1
Detailed=0
ShowActivity=1
ToggleKey=F3
StartVisible=1
Margin=12
Opacity=224
AnimationDurationMs=200
AnimationMode=unfold
```

| Setting | Default | Accepted values |
|---|---:|---|
| `Enabled` | 1 | 0 disables the overlay worker; 1 enables the panel and its hotkey. |
| `Detailed` | 0 | 1 always displays rejected, quarantined and error counters. Warnings also display them when this is 0. |
| `ShowActivity` | 1 | 1 adds a row for discovered ASIs, executed/queued tasks and service calls; 0 hides it. |
| `ToggleKey` | F3 | A named keyboard key. The footer shows the selected key. |
| `StartVisible` | 1 | 0 starts hidden; 1 starts shown. The configured hotkey toggles either state. |
| `Margin` | 12 | 0-96 logical pixels from the client edge. |
| `Opacity` | 224 | 96-255 for the card background; text remains opaque. |
| `AnimationDurationMs` | 200 | 0-2000 milliseconds for a full reveal/collapse. 0 switches instantly. |
| `AnimationMode` | unfold | `unfold` expands upward; `fade` fades the stationary rounded card. |

Key names are case-insensitive. Supported choices include `F1` through `F24`,
`A` through `Z`, `0` through `9`, `HOME`, `END`, `INSERT`, `DELETE`, `PAGEUP`,
`PAGEDOWN`, `PAUSE`, `SPACE`, `ESCAPE` and `TAB`. For example, `ToggleKey=F8`
changes both the shortcut and the on-screen hint to F8. Invalid keys fall back
to F3. The shortcut changes panel visibility; scripts continue to run.

Detailed error counters do not double-count a task exception that increments
both task and callback counters. Large displayed counters are capped with a
`+` suffix; full values remain in the diagnostics API and log.


Remove/rename .asi and restart to disable a module. A failing Init return must have rolled back all
its own work; Shutdown must stop/join all module-owned threads before return.

## Directory-first discovery

No central ASI manifest or allowlist is used. Every ordinary top-level .asi
file is discovered automatically. The Hook DLL is optional and is discovered at
`<game>/extra/ScriptHookVI.dll`, outside the `native-libraries.json` registry. A central scripts/manifest.json
is ignored. To disable a script simply remove it or rename its extension and
restart.

Optional per-module metadata, named <filename>.asi.json, can declare schema
1, a lowercase id, a version, enabled, and depends (a list of module IDs).
No sidecar is required. Dependencies are ordered before dependants; unavailable
or disabled dependencies prevent dependants from initializing. Duplicate IDs,
missing dependency IDs, malformed metadata and cycles reject the load plan
before any ASI initialization. Schema 1 versions remain descriptive labels. Schema 2 adds explicit numeric
dependency constraints; see below. The UTF-8 session log is written to the game root as `ScriptHookVI.log` (UTC, PID/TID). Every Hook initialization opens it with CREATE_ALWAYS, truncating the previous session rather than appending. Logging is asynchronous, bounded and best effort. Do not log every frame.

## ABI 1 additive extension

- SunwardHookVersion(): packed version 0x00040500 (0.4.5).
- SunwardHookGetStats(out, out_size): atomic best-effort counters readable from
  callbacks and worker threads; not a transactional snapshot. Also available
  via host->get_stats if the host size covers that field.
- SunwardHookGetModuleInfo(index, out, out_size): record by discovery index,
  including rejected/unloaded modules. Nonblocking gate: returns SUNWARD_BUSY
  during another lifecycle operation, tick or callback. Record remains until
  next successful discovery. Pass the size of the V1 or V2 buffer actually allocated.
- Existing ABI prefix, monitor_control, and original exports are unchanged.
  Check host->size against the end offset of each optional field, not the
  full current struct size. V1 requires the original size/abi/log prefix.

Stats include discovery, loaded/rejected/quarantined counts, active tick count,
tick invocations, callbacks, callback exceptions, cumulative and peak
microseconds. ABI-compatible V2 tail structs optionally add aggregate task and
service counters, per-module task timings and caller-side service counts.
Service execution time is not measured separately. V1 callers passing
the original struct sizes continue to receive the original prefix. Module
records include state, basename, Win32 load error, init
status, load time and tick measurements. Time values are elapsed CPU-side
wall-clock intervals, not GPU timestamps. Counters reset on initialization.

## Host API 0.4

The ABI 1 host structure is extended only by size-gated tail fields. Existing
ABI 1 modules keep the original prefix. Each module receives its own host
structure and opaque module context; it must retain the pointer only until its
Shutdown returns.

Confirmed capabilities in this release:
- GameThread: query whether the caller is on the Hook's owner callback thread.
  This does not establish that arbitrary gameplay-native functions are safe there.
- Task queue: enqueue a native callback from a module-owned worker; the frame
  thread drains at most 32 callbacks per frame. Capacity is fixed at 256,
  priorities are 0..3 (3 is highest), equal scores are FIFO, and queued tasks
  receive a capped age bonus every eight frames. Admission reserves one slot
  for each loaded module with no pending task; producers already queued share
  the rest. Idle/faulted loaded modules still reserve a slot, so a lone producer
  among 100 loaded modules can queue at most 157 tasks. BUSY can mean either a
  full queue or reserved capacity. This is not a universal priority-fairness
  or startup guarantee. The frame limit is a callback count, not a time budget.
  Before Shutdown, the host marks the
  context inactive and removes incoming services and queued work; Shutdown
  must join all module workers before unloading.
- Service registry: register a named/versioned callback during Init and call
  it synchronously from a host-established Init/Tick/task/service callback. The registry returns data through
  caller-owned buffers; it never exposes a provider's raw context pointer.
  Duplicate names are rejected. Services are removed when the provider stops.
  These legacy entry points retain their opaque integer version comparison;
  use the services extension below for exact major compatibility.
- Module profiler: per-module Tick/task totals, maxima, call counts and service
  calls, plus aggregate scheduler counters in the size-gated HookStatsV2 tail.
- Input: a size-versioned snapshot copied from ScarlettPort's existing
  GameInput HLE source. It exposes up to four XInput/selected host pad states
  and 64 held-key records, including scan code and translated character.
  The snapshot is read-only, cached by the existing HLE input poller, and reports
  available=0 until that poller has produced its first sample. It does not
  invent game-native input calls or alter the title's own input delivery.

Entity, Player and World capabilities remain unset. Their reserved extension
names return SUNWARD_NOT_READY. The internal generation-handle table is tested
with copied synthetic identities, but is not a gameplay API. It does not read
game memory or prove that a registered game object remains alive. The future
adapter must supply reliable identity/incarnation and destruction/reset
observation plus a protected validation-and-copy operation. See the
source evidence and remaining ABI gates (internal record).

## Actionable startup diagnostics

A bad sidecar now identifies its filename and the cause: malformed JSON with
byte offset, missing/wrongly typed fields, duplicate keys/IDs, missing provider,
version mismatch, cycle or depth limit. Version mismatches name the requested
major/minimum minor and the provider's actual version. These checks finish
before any ASI Init callback runs. The startup log preserves the reason rather
than replacing it with a generic manifest error; after correcting the file,
initialization may be retried. Diagnostics are bounded single lines and do not
include the source JSON payload.

The input bridge also normalizes the published snapshot's reported size to the
V1 bytes it actually caches. A future publisher with a larger input structure
therefore remains safe for an existing V1 reader; rejected publishes leave the
last valid snapshot intact. ABI 1 and existing exports remain unchanged.

## Numeric dependency constraints

Schema 2 extends the existing per-module sidecar:

```json
{
  "schema": 2,
  "id": "example.consumer",
  "version": "1.0.0",
  "depends": [{"id": "example.provider", "major": 1, "min_minor": 3}]
}
```

A constrained provider must have a strict `major.minor.patch` version, with
three unsigned 32-bit decimal components, no leading zeros, signs or suffixes.
Its major must match exactly and its minor must meet `min_minor`; patch is
informational for this rule. This is not a full SemVer range language. A schema
1 provider may satisfy a constraint only if its version has the same numeric
form. All constraints are checked before loading modules. Module package
versions and service wire-ABI versions are separate contracts. Startup
dependencies do not automatically suspend consumers after a later provider
fault; callers must handle an unavailable service.

## Versioned API extensions

The one new size-gated `host->query_api` tail field discovers feature tables.
Future APIs can be added behind this dispatcher without changing the existing
host prefix or service callbacks. Querying requires an exact interface major
and a supported minimum minor. Unknown/incompatible interfaces return
SUNWARD_UNSUPPORTED; known gameplay features without verified adapters return
SUNWARD_NOT_READY. The output buffer is not modified on failure.

```cpp
#include "sunward_extensions.h"
#include <cstddef>

SunwardServicesApiV1 services{};
if (host->size >= offsetof(SunwardScriptHostV1, query_api) + sizeof(host->query_api)
    && host->query_api) {
    const auto status = host->query_api(host->module_context,
        SUNWARD_SERVICES_API_NAME, 1, 0, &services, sizeof(services));
    // Use the table only after SUNWARD_OK. Cache it until Shutdown returns.
}
```

The `sunward.services` interface (major 1, minor 0) supplies V2 service calls:

- The provider registers `(name, major, minor)` only during Init.
- A caller requests the exact service major and a minimum compatible minor.
- Different majors may coexist; a duplicate `(name, major)` returns BUSY.
- Legacy and V2 service namespaces are separate; no implicit translation occurs.
- The copied table contains host dispatchers, never unloadable plugin pointers.
- Service requests and responses remain caller-owned buffers. Providers must
  define their sizes and compatibility rules; a version number alone cannot
  validate arbitrary payload semantics.
- Calls require the owning module's current host callback and matching context.
  Outgoing Shutdown calls may reach dependencies that are still active.
- Synchronous service nesting is limited to 16. Cycles return BUSY at that
  depth. Lifecycle reentry from a callback also returns BUSY.
- Provider exceptions revoke that provider's services and tasks. A module
  revoked during a successful Init receives Shutdown and is rejected, rather
  than being reported as ACTIVE.

## Scheduling and fault policy

The hot path dispatches only modules with a Tick export; no per-tick allocation,
directory scan or iteration over inactive modules. A C++ exception in Tick
disables that callback until restart. A C++ exception escaping ABI negotiation,
Init or Shutdown quarantines the DLL (intentionally keeps its reference mapped),
blocks reinitialization and causes Shutdown to report failure so the runtime
keeps the Hook mapped. Native crashes, access violations, hangs, corrupted
memory, foreign-language exceptions and malicious modules are NOT contained.
The C ABI contract requires plugins not to throw; the MSVC C++ catch path is
best-effort defense only. ScarlettPort calls Tick synchronously on the selected ORIGIN frame-wait thread.
That selection does not prove gameplay entity ownership. The bridge initializes
lazily on the first such frame and currently shuts down through that thread's
TLS destructor. The native tests exercise explicit Shutdown outside DllMain;
they do not validate in-game TLS/loader-lock teardown. Delta time uses a
monotonic per-thread clock; the first Tick receives 1/60 second. Slow native
scripts can extend a frame and cannot be preempted safely. The host logs
aggregate and per-module timings at startup and every 600 frames.

No hot reload, game-specific native invocation, remote process injection or
binary patching. This is not a sandbox and is not compatible with third-party
ScriptHook ASI ABIs.

## Tick dispatcher benchmark

CTest target tick_dispatch_benchmark runs two synthetic scenarios at 1, 10,
50 and 100 ASIs. `dispatch` increments one atomic counter per Tick.
`tasks_services` attempts one queued task and calls one echo service per ASI
per Tick. Each case warms 100 frames and measures 2,000 Tick calls with a
monotonic clock, reporting mean, p50, p95, p99 and maximum latency. It also
checks counters, per-frame task limits, explicit BUSY backpressure and complete
draining after submissions stop. The equal-priority mixed cases require every
module to make measured progress and report per-module completion counts.
These are host measurements, not game FPS, GPU time,
game-native work or real-script performance.

CTest target game_thread_scheduler_services verifies worker enqueue, owner
thread identity, capacity, initial priority order, legacy services, counters
and copied input. It does not establish an unconditional fairness guarantee.
The HLE-side unit test separately validates the fixed InputSnapshotV1 layout
and keyboard/gamepad conversion; that Rust test is not part of this CTest run.

Additional probes validate versioned cross-module services, recursion and
lifecycle reentry, provider exceptions during Init, schema-2 constraints,
original ABI buffer boundaries and host-only handle invalidation. The previous release measurements and their limits are retained in
validation-0.4.1.md (internal record). The 0.4.2 checks are recorded in
validation-0.4.2.md (internal record). The 0.4.3 overlay and F3 checks are recorded in
validation-0.4.3.md (internal record).

## Optional installation

Install the Hook in an `extra` subdirectory of the folder containing the game EXE.
The final path is `<game>/extra/ScriptHookVI.dll`. Keep ASI modules in
`<game>/scripts` and the optional `ScriptHookVI.ini` beside the game EXE.
The Hook needs no entry in `native-libraries.json`; remove the old `script-hook`
entry when upgrading an existing installation. Copies under `libraries` do not
opt in to Hook loading.

The launcher discovers top-level DLLs in `extra` on each launch. An absent or
empty directory starts without extra modules. To disable the Hook, remove it
or rename its `.dll` extension and restart the game. Other extra DLLs are loaded
as native Windows modules; only Script Hook uses its known initialization API.
Hook initialization and ASI callbacks still run on the game thread.

After building, the dedicated CMake component installs only the Hook DLL:

    cmake --install build --config Release --component ScriptHookVI --prefix "C:/path/to/game"

See the integrating runtime documentation for optional DLL directory rules,
load diagnostics and the direct runtime argument.

## Build and tests

    cmake -S . -B build -A x64
    cmake --build build --config Release
    ctest --test-dir build -C Release --output-on-failure

The overlay probes validate premultiplied pixels, transparent corners, smooth
alpha coverage, DPI dimensions, real layered-window styles, click-through,
anchor geometry, lifecycle recovery, and INI/state handling. The manifest
probe verifies diagnostic detail, preflight-before-callback behavior and
successful retry. These synthetic checks do not substitute for a game launch.

Outputs: ScriptHookVI.dll/import library, SDK example, monitor and console
ASI, lifecycle/console/SDK probes and test-only fixtures. Never install test
fixtures into the real game's scripts directory. Existing installed 0.1.x ASIs
were tested against 0.2.0 without rebuilding them.


<!-- sunward-sdk:start -->
## Unified SunwardSDK

**SunwardSDK — единый SDK для C++17 ASI-модулей.** Он включает существующий C ABI, общую обёртку `sunward::sdk::Host` и функции `sunward::sdk::configuration`. Script Hook VI, Performance Monitor и плагины используют общую реализацию конфигурационных операций. Модуль публикует обычные `SunwardScriptAbi`, `SunwardScriptInit`, `SunwardScriptShutdown` и, при необходимости, `SunwardScriptTick`.

Самостоятельный CMake entry — `sdk/CMakeLists.txt`; статическая цель называется `SunwardSDK`, её alias — `Sunward::SDK`:

```cmake
add_subdirectory("${SUNWARD_HOOK_ROOT}/sdk"
                 "${CMAKE_BINARY_DIR}/sunward-sdk")
target_link_libraries(MyASI PRIVATE Sunward::SDK)
```

Публичные заголовки: `include/sunward/sdk/host.h` и `include/sunward/sdk/configuration.h`. Для MSVC SDK и ASI используют статический CRT `/MT` (`/MTd` в Debug). Полная настройка `.asi`, экспортов и сборки приведена в [руководстве SDK](docs/sdk.md); готовый исходник — [examples/sdk_plugin.cpp](examples/sdk_plugin.cpp).

Компонент установки `ScriptHookSDK` также содержит CMake-пакет: после его установки плагин может использовать `find_package(SunwardSDK CONFIG REQUIRED)` и ту же цель `Sunward::SDK`.

Основные функции:

- `Host::status()` и `supports(mask)` проверяют таблицу и заявленные возможности; `log`, `get_stats`, `is_game_thread`, `enqueue_task`, `register_service`, `call_service`, `input_snapshot`, `query_api` оборачивают существующий API. Размер таблицы, callback и capability проверяются перед вызовом. Отсутствующая возможность возвращает `SUNWARD_UNSUPPORTED`.
- `configuration::adjacent_path(&module_anchor, L"MyPlugin.ini")` находит INI рядом с ASI/DLL по адресу статического объекта модуля.
- `configuration::read_value(...)` читает ограниченную строку из существующего INI; семантическая проверка ключа и выбор defaults остаются у компонента.
- `configuration::create_if_missing(path, defaults)` создаёт полный INI в конце успешной Init. Существующий файл, комментарии и пользовательские значения сохраняются. Лимит — 64 KiB; ошибка создания может обрабатываться без отказа работающего плагина.

В примере автоматически появляется `SunwardSDKExample.ini` рядом с `SunwardSDKExample.asi`:

```ini
[SDKExample]
greeting=Hello from Sunward SDK.
```

Конфигурация читается один раз в Init; в Tick используются подготовленные значения. `Host` и `module_context` заимствованы у хоста: после остановки своих потоков в Shutdown сбросьте host view и полученные таблицы API. Точные сигнатуры, статусы, правила потоков и полный минимальный плагин описаны в [docs/sdk.md](docs/sdk.md).
<!-- sunward-sdk:end -->


### Script Hook VI 0.4.6: game identity and compatibility

The runtime loads ScriptHookVI in-process through the existing optional extra-library
mechanism. The host resolves the runtime-selected game EXE (or the legacy GTA6.exe
fallback), reads PE VERSIONINFO once per initialization, and logs PID, x64, source,
FileVersion, ProductVersion, Hook ABI/version and the initialization result.
Missing version data is UNKNOWN. File metadata is diagnostic, not cryptographic
proof of compatibility or of an official game release.

Plugins use SDK Host::game_identity(SunwardGameIdentityV1&) and
Host::log_game_identity(name). The new callback is an optional size-gated ABI-1
tail; older hosts return UNSUPPORTED. The snapshot is reset at shutdown.
Version-sensitive ordinary ASIs MUST declare a schema 3 sidecar next to the ASI:
e.g. Example.asi.json with
    {"schema":3,"id":"example","version":"1.0.0","game_file_versions":["9.9.25.0"]}
The values are examples, not a compatibility assertion. Specify only tested exact
four-component PE FileVersion values. Unknown or incompatible versions reject the
module before LoadLibrary. Schema 1/2 and unmanifested legacy ASIs retain their
existing behavior and are logged as UNDECLARED, not certified compatible.
The early optional NoIntro runtime path is independent of normal ASI loading;
it uses exact video metadata, not build-specific addresses. No new early modules
are enabled by this release. The overlay displays the cached game version.

### Script Hook VI 0.4.7 — guest API integration report

ScriptHook is loaded in-process by Scarlett Runtime from the game's confined
extra/ScriptHookVI.dll selection. Its Init/Tick/Shutdown callbacks run from
the guest ORIGIN frame callback; this is not remote-process injection into
GTA6.exe. The runtime supplies the mapped guest PE identity, CodeView key,
static import-binding provenance, and only the native adapters that passed
their install guards. The Hook records this snapshot in ScriptHookVI.log and
exposes it through the size-gated ABI-1 SDK Host::game_integration() API.

The outer executable's Windows VERSIONINFO is reported as the executable
container version. The inner guest PE has no VERSIONINFO in the current
9.9.27.0 package, so its exact build is identified by BLAKE3 and CodeView key.
Schema 4 plugin manifests use game_builds with exact 64-character BLAKE3
identities; schema 3 game_file_versions remains a wrapper PE version check.
No Entity/Player/World API is advertised until its calling convention,
object lifetime, thread ownership and build guards are independently verified.

### Gameplay API and validation status

The optional ABI-1 integration report records measured import-binding evidence and runtime adapter status. It is not a callable private gameplay interface. Entity, Player, World, Script VM and game events are reserved extension queries; they return NOT_READY and their capabilities stay unset until a verified native implementation is available.

The deterministic Developer Console test checks commands, history, completion, native rendering, resource lifetime and reload. The separate developer_console_keyboard test requires an interactive foreground window. CTest marks it skipped if Windows does not grant that prerequisite; a skip is not a keyboard pass. After the test starts, lost focus fails it and prevents further keyboard input.

### Script Hook VI 0.4.8 - live session health

The existing ABI-1 statistics export now negotiates SunwardHookStatsV3.
The new tail reports session uptime, completed Tick callbacks, input publication
count, and monotonic age of the last completed Tick and last received input
snapshot. This is measured Hook activity, not game FPS or proof of healthy
gameplay simulation. Missing observations use SUNWARD_SESSION_AGE_UNKNOWN.
A stopped session reports no live flags. Earlier V1/V2 readers remain supported.

The status card can display Frame: WAIT/LIVE/STALE and Input:
WAIT/LIVE/UNAVAILABLE/STALE. STALE means no observation within 2.5 seconds,
not necessarily a frozen game. Set ShowHealth=0 under [Overlay] to hide the
extra row. Existing configuration files remain unchanged. The log records the
first completed Tick and first available input snapshot, without storing keys
or controller contents. Private gameplay APIs still return NOT_READY.

### Script Hook VI 0.4.9 - running game version

The title version is no longer the outer executable/engine VERSIONINFO.
The runtime's existing guest BLAKE3 report is matched against an exact
package-version catalog only after the ORIGIN frame callback is observed.
The current title package declares version 1.0.2.1 in both appxmanifest.xml
and MicrosoftGame.Config. Its inner PE has no VERSIONINFO. The catalog
binds that package version to the measured guest hash, not the mutable
wrapper version. Unknown hashes or reports without an observed guest
frame return UNKNOWN. The legacy GameIdentityV1 and Schema 3 still
describe the selected outer EXE for ABI compatibility; Schema 4 uses
the guest hash for code compatibility.

Use the size-gated SDK Host::title_version() / SunwardHookGetTitleVersion
to retrieve the title package version, source, flags and full guest
hash. The panel and common plugin startup logs use this title version.
This is package metadata associated with an exact guest build, not a
claim that an official in-game version getter was located.

### Script Hook VI 0.4.10 - built-in Developer Console

Developer Console is now compiled into ScriptHookVI.dll and owned by the Hook
lifecycle. No console ASI or separate console version is required. The host
ignores obsolete SunwardDeveloperConsole.asi and DeveloperConsole.asi files
without deleting them. Existing ASI dependencies remain unaffected.
The console starts with the Hook and is stopped and joined before unloading
modules. Use tilde in the focused game window to open it; F3 still controls
the status card. Set Enabled=0 in the [Console] section of ScriptHookVI.ini
to disable it on the next launch. Existing INIs are preserved.

The scripts command shows published managed ASI state, actual PE versions,
manifest versions, errors and Tick metrics. The api command reports the
running title version, guest build and import binding; status shows observed
Tick and input freshness. Private gameplay APIs remain NOT_READY.
Read-only module diagnostics are exposed through ABI-1 SDK snapshots,
sampled no more frequently than 250 ms on Tick and immediately at lifecycle
boundaries. The console is not counted as an ASI.

### Script Hook VI 0.4.11 - simpler SDK

Use the umbrella header sunward/sdk/sdk.h. The new SUNWARD_SDK_PLUGIN
and SUNWARD_SDK_TICK_PLUGIN macros generate the existing ABI-1 exports
from a C++ plugin object with init(Host), shutdown(Host), and optional
tick(Host,double). Set a required capability mask if needed. No Tick
export is generated for a plugin that does not need frame callbacks.

configuration::File wraps the existing validated read/create-only INI
functions. Services wraps the major/minor service registry with typed
plain payloads and checked version negotiation. See docs/sdk.md and
examples/sdk_plugin.cpp; examples/standalone/CMakeLists.txt builds a
standalone ASI against the installed SDK package.

### Script Hook VI 0.4.12 - Sunward SDK events and console commands

The single public umbrella header is now sunward/sdk/sdk.h. Rebuild source
plugins with the new include; there is no separate development kit or ABI.
The SDK CMake target Sunward::SDK and ABI 1 are unchanged.

SDK Events subscribes to observed Hook lifecycle events: first accepted
Tick, frame begin, input availability transition and session stopping.
SDK Console registers namespaced commands such as example.echo during Init.
Help and Tab completion include registered commands. Execution is queued
from the UI worker and dispatched only on the Hook owner thread. Replies
are bounded. Registrations are revoked on failed Init, callback failure and
shutdown. No title-native gameplay event or private Entity/Player/World/VM
interface is exposed by this release.

### Script Hook VI 0.4.13 - game frame and input context

SDK Game::frame() exposes a copied context for each accepted Hook Tick:
frame index, delta, phase and a stable GameInput adapter sample. The same
sample is visible to subscriptions, queued commands, tasks and Tick.
Runtime events minor 1 adds INPUT_SAMPLE and FRAME_END. INPUT_SAMPLE is
a newly observed producer timestamp, not a physical key edge or device
event. V4 statistics and Game::input_health() distinguish Hook publication
cadence from new source samples. The input console command reports only
aggregate counts and observed ages. The api command distinguishes observed
callbacks, installed adapters, bound imports, and present exports. Native
Entity, Player, World, Script VM and game events are still NOT_READY.

### Script Hook VI 0.4.14 - simpler game-aware plugins

Sunward SDK now offers value results for Game::frame(), Game::version(),
Game::integration() and Game::input_health(), an owning FrameInput view,
and checked member-function adapters for Events, Console and deferred tasks.
A single Host::extension() implementation validates capability, table size,
major/minor version and callback fields. The C ABI and manual exports remain
unchanged. The standalone SDK example registers example.status and observes
the first Hook frame without an empty Tick callback. Input helpers report
copied GameInput observations, never inferred gameplay actions or physical
device identities. Full key lists can be truncated; absence is then UNKNOWN.
Private gameplay interfaces remain unavailable.

### Script Hook VI 0.4.15 - final SDK usability release

Sunward SDK provides a read-only Diagnostics facade, explicit health states
for Tick, input publications and producer sample freshness, bounded module
lists with one sample generation, and fresh-input convenience methods.
The built-in console uses the same diagnostic layer. The CMake function
sunward_add_plugin creates an ASI linked to the SDK, with the correct
suffix, C++ standard and MSVC runtime. The quickstart guide is included in
the installable SDK package. ABI 1, all existing C exports and older SDK
source interfaces remain unchanged. No new private gameplay native is claimed.
