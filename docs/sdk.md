# SunwardSDK: C++ плагины Script Hook VI

**SunwardSDK — единый SDK для модулей `.asi` под Windows x64 и C++17.** Он объединяет C ABI хоста, обёртку `sunward::sdk::Host` и общие функции работы с конфигурацией. Script Hook VI, Performance Monitor и новые плагины используют одну реализацию общих операций.

Контракт загрузки остаётся ABI 1: плагин получает `SunwardScriptHostV1` в `SunwardScriptInit` и публикует обычные экспорты `SunwardScriptAbi`, `SunwardScriptInit`, `SunwardScriptShutdown`. Покадровый `SunwardScriptTick` необязателен. C++-обёртки проверяют размер таблицы, наличие callback и требуемые capability, а вызовы продолжают возвращать статусы SDK.

## Game executable identity and diagnostics

The native runtime loads Hook inside the game execution context on the
game-owned frame thread. Before Init it optionally calls
`SunwardHookConfigureGameExecutable(exact_absolute_game_exe)`. The Hook validates
the path and on Init logs its PE VERSIONINFO `FileVersion`/`ProductVersion`
to `<game>/ScriptHookVI.log`, together with Hook version and ABI. If the
current runtime does not call the extension, the Hook reads
`<game>/GTA6.exe`. Never use `GetModuleFileNameW(nullptr)` to determine game
version: that names the Sunward runtime EXE, not the recompiled title.
Missing/invalid resources are labeled **unavailable**; never assert that
the Windows file version equals the publisher's marketing release version.

## SDK 0.4.5: common overlay controls and richer Hook status

One SDK, one installable CMake target: `Sunward::SDK`. The umbrella header `<sunward/sdk/sdk.h>` provides
the versioned C ABI, safe `Host`, adjacent INI helpers and the reusable
`overlay_controls.h`.

`sunward::sdk::VisibilityToggle` handles the focused hotkey rising edge.
`sunward::sdk::RevealAnimation` uses monotonic milliseconds for reversible
smoothstep animations without Win32 or global hooks. A plugin still owns its
own rendering and input sampling.

Hook 0.4.5 accepts these additional keys in `<game>/extra/ScriptHookVI.ini`:

```ini
[Overlay]
ShowActivity=1
AnimationMode=unfold
AnimationDurationMs=200
```

`ShowActivity=1` displays found modules, tasks executed/queued and
service calls; ABI-1 V1 hosts display Tick/callback totals. These are counts,
not FPS or instantaneous queue depth. `AnimationMode=unfold` expands upward
from the bottom left; `fade` keeps the rounded card in place while fading.
Missing or invalid values use documented defaults. Existing user INIs are
never rewritten, and ABI 1 remains compatible with existing ASIs.

## Файлы SDK

Все пути в таблице указаны относительно `NativePC/NativeScriptHook`.

| Путь | Назначение |
|---|---|
| [include/sunward/sdk/sdk.h](../include/sunward/sdk/sdk.h) | Общий SDK-заголовок: Host, конфигурация, переключение и анимация. |
| [include/sunward/sdk/overlay_controls.h](../include/sunward/sdk/overlay_controls.h) | Универсальные классы для отображения и анимации без Win32. |
| [include/sunward_script_hook.h](../include/sunward_script_hook.h) | C ABI: экспорты, статусы, capability, структуры и callback-типы. |
| [include/sunward/sdk/host.h](../include/sunward/sdk/host.h) | Обёртка `Host` для существующих функций хоста. |
| [include/sunward/sdk/configuration.h](../include/sunward/sdk/configuration.h) | Публичные функции поиска, чтения и создания соседнего INI. |
| [src/sdk/configuration.cpp](../src/sdk/configuration.cpp) | Общая реализация конфигурационного I/O. |
| [sdk/CMakeLists.txt](../sdk/CMakeLists.txt) | Самостоятельная статическая цель `SunwardSDK` и alias `Sunward::SDK`. |
| [examples/sdk_plugin.cpp](../examples/sdk_plugin.cpp) | Компилируемый пример `SunwardSDKExample.asi`. |

`Host` передаёт вызовы через таблицу, полученную от хоста. Статическая библиотека `SunwardSDK` компонуется в ваш ASI. Подкаталог `sdk` можно подключить из самостоятельного проекта плагина.

## Подключение нового ASI через CMake

Скопируйте [пример](../examples/sdk_plugin.cpp) в `plugin.cpp` своего проекта и создайте такой `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.25)
project(SunwardSDKExample LANGUAGES CXX)

set(SUNWARD_HOOK_ROOT "" CACHE PATH "Path to NativePC/NativeScriptHook")
add_subdirectory("${SUNWARD_HOOK_ROOT}/sdk"
                 "${CMAKE_BINARY_DIR}/sunward-sdk")

add_library(sdk_plugin MODULE plugin.cpp)
target_link_libraries(sdk_plugin PRIVATE Sunward::SDK)
target_compile_features(sdk_plugin PRIVATE cxx_std_17)
set_target_properties(sdk_plugin PROPERTIES
    OUTPUT_NAME "SunwardSDKExample"
    PREFIX ""
    SUFFIX ".asi"
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
```

`SunwardSDK` — имя самой цели; `Sunward::SDK` — её alias. Для MSVC используйте одинаковый статический CRT у SDK и плагина: `/MT` в Release, `/MTd` в Debug, как в примере выше.

Пример сборки с генератором Visual Studio:

В примерах явно выбран Visual Studio 2022. Для другой установленной версии выберите соответствующее имя генератора из `cmake --help`. Параметр `-G` делает команды независимыми от переменной окружения `CMAKE_GENERATOR`. Для Ninja откройте x64 Developer PowerShell, используйте `-G Ninja -DCMAKE_BUILD_TYPE=Release` и уберите `-A x64`. При смене генератора создайте отдельный каталог сборки.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DSUNWARD_HOOK_ROOT="C:/dev/SunWard/NativePC/NativeScriptHook"
cmake --build build --config Release --target sdk_plugin
```

Поместите `SunwardSDKExample.asi` в `<game>/scripts/`. Для собственного плагина измените `OUTPUT_NAME`, имя INI и имя его секции согласованно. Экспорты должны иметь C linkage, `__cdecl` и `__declspec(dllexport)`, как в исходнике ниже.

### Установка SDK как CMake-пакета

SDK можно собрать и установить отдельно из подкаталога `sdk`:

```powershell
cmake -S C:/dev/SunWard/NativePC/NativeScriptHook/sdk -B build-sdk -G "Visual Studio 17 2022" -A x64
cmake --build build-sdk --config Release --target SunwardSDK
cmake --install build-sdk --config Release --component ScriptHookSDK --prefix C:/dev/SunwardSDK
```

В проекте плагина замените `add_subdirectory(...)` на `find_package(SunwardSDK CONFIG REQUIRED)` и укажите `-DCMAKE_PREFIX_PATH=C:/dev/SunwardSDK` при конфигурации. Остальная настройка ASI остаётся такой же; цель для линковки — `Sunward::SDK`.

В установленном пакете заголовки находятся в `include/`, статическая библиотека — в `lib/`, CMake-конфигурация — в `lib/cmake/SunwardSDK/`, а пример и руководство — в `share/SunwardSDK/`.

## Минимальный плагин с конфигурацией

Это тот же пример, который находится в `examples/sdk_plugin.cpp`. Он читает готовое приветствие один раз в Init, отправляет короткую задачу в очередь хоста и создаёт `SunwardSDKExample.ini` в конце успешной инициализации. При отсутствии очереди у старого ABI-1 хоста приветствие записывается непосредственно во время Init.

```cpp
#include <sunward/sdk/host.h>
#include <sunward/sdk/configuration.h>
#include <algorithm>
#include <iterator>

namespace {
namespace configuration = sunward::sdk::configuration;
sunward::sdk::Host host;
int module_anchor = 0; // Address belongs to this ASI, not the launcher or CWD.
bool initialized = false;
constexpr wchar_t default_greeting[] = L"Hello from Sunward SDK.";
wchar_t greeting[160]{};
constexpr char defaults[] =
    "; Created beside SunwardSDKExample.asi after successful initialization.\r\n"
    "; Existing files and user comments are never overwritten.\r\n"
    "[SDKExample]\r\n"
    "greeting=Hello from Sunward SDK.\r\n";

void __cdecl startup_task(void*) noexcept {
    // Tasks run on the game thread. Keep callbacks short; load configuration
    // once in Init, not on every frame or inside a scheduled task.
    if (initialized) (void)host.log(greeting);
}
}

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() noexcept {
    return SUNWARD_SCRIPT_ABI;
}

extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(
    const SunwardScriptHostV1* api) noexcept {
    if (initialized) return SUNWARD_BUSY;
    host = sunward::sdk::Host(api);
    const auto ready = host.status();
    if (ready != SUNWARD_OK) { host = sunward::sdk::Host{}; return ready; }
    try {
        std::fill(std::begin(greeting), std::end(greeting), L'\0');
        std::copy(std::begin(default_greeting), std::end(default_greeting), greeting);
        bool game_thread = false;
        const auto thread_status = host.is_game_thread(game_thread);
        if (thread_status != SUNWARD_UNSUPPORTED
            && (thread_status != SUNWARD_OK || !game_thread)) {
            host = sunward::sdk::Host{};
            return thread_status == SUNWARD_OK ? SUNWARD_WRONG_THREAD : thread_status;
        }
        const auto path = configuration::adjacent_path(&module_anchor, L"SunwardSDKExample.ini");
        wchar_t configured[std::size(greeting)]{};
        if (configuration::read_value(path, L"SDKExample", L"greeting",
                configured, std::size(configured))) {
            for (std::size_t i = 0; i < std::size(greeting); ++i) greeting[i] = configured[i];
        }
        const auto queued = host.enqueue_task(startup_task);
        if (queued != SUNWARD_OK && queued != SUNWARD_UNSUPPORTED) {
            host = sunward::sdk::Host{};
            return queued;
        }
        initialized = true;
        if (queued == SUNWARD_UNSUPPORTED) startup_task(nullptr); // Older ABI-1 host.
        // Initialization has succeeded. Creation is separate from loading and
        // optional: a read-only directory does not disable a working plugin.
        if (configuration::create_if_missing(path, defaults) == configuration::CreateResult::unavailable)
            (void)host.log(L"SDK example loaded; its configuration file could not be created");
        return SUNWARD_OK;
    } catch (...) {
        initialized = false;
        host = sunward::sdk::Host{};
        return SUNWARD_INTERNAL_ERROR;
    }
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double) noexcept {
    // Optional per-frame work belongs here. This example only schedules startup.
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() noexcept {
    initialized = false;
    host = sunward::sdk::Host{}; // Never retain/use the borrowed host after Shutdown.
}
```

В этом примере Tick оставлен пустым для демонстрации сигнатуры. Если покадровой работы нет, этот экспорт можно убрать. Задача использует уже прочитанную строку: чтение и запись INI остаются в Init. Перед каждой новой инициализацией пример восстанавливает встроенное значение, поэтому отсутствующий или некорректный конфиг не сохраняет настройку от предыдущего запуска модуля.

## Конфигурация рядом с модулем

Публичный namespace — `sunward::sdk::configuration`.

| Функция | Поведение |
|---|---|
| `adjacent_path(module_anchor, filename)` | Возвращает абсолютный путь рядом с ASI/DLL, которому принадлежит адрес `module_anchor`. При ошибке возвращает пустой путь. |
| `read_value(path, section, key, buffer, capacity)` | Читает одну строку из существующего INI; возвращает `bool`. Файл остаётся неизменным. |
| `create_if_missing(path, defaults)` | Публикует полный файл с начальными настройками, если его ещё нет; возвращает `CreateResult`. |

Для anchor подходит адрес статического объекта в вашем ASI, например `int module_anchor;` из примера. Так путь связан с модулем при любом рабочем каталоге процесса. `filename` должен быть простым именем вида `MyPlugin.ini`: без каталогов, диска, ADS, нулевых символов и завершающих пробелов/точек. Родительские каталоги автоматически не создаются.

Лимит файла — `configuration::maximum_file_size`, **64 KiB**. Имена секции и ключа должны быть непустыми и не длиннее 255 символов; переводы строк и нулевые символы не допускаются. Ёмкость буфера задаётся в `wchar_t`, включая место для завершающего нуля, и должна находиться в диапазоне 2–65537. Передавайте `std::size(buffer)`, как в примере.

`read_value` читает обычный файл; каталоги и файлы с reparse point не принимаются. Отсутствующий или недоступный файл, превышение лимита файла, пустое значение и значение, не помещающееся в буфер, дают `false`. При доступном буфере он очищает `buffer[0]`. **Выбор defaults и проверка смысла значения принадлежат плагину:** заранее задайте настройки, присваивайте прочитанное значение только после проверки enum, диапазона или формата. Общий helper предоставляет ограниченное чтение строки; он не угадывает тип ваших ключей.

Вызывайте `create_if_missing` в конце Init, когда обязательная инициализация уже выполнена. Строку `defaults` задавайте как непустой ASCII-текст размером до 64 KiB; в образце используются строки с `\r\n` и поясняющие комментарии.

| `CreateResult` | Что означает |
|---|---|
| `created` | Новый полный INI успешно создан. |
| `already_exists` | Обычный файл уже существовал или его успел создать другой вызов. Его байты сохранены. |
| `unavailable` | Файл создать не удалось либо параметры/путь не подходят. Плагин может продолжить работу с уже выбранными настройками. |

Запись производится через временный файл и публикацию без замены существующего. Комментарии, неизвестные секции и пользовательские значения в готовом INI сохраняются. Новые defaults автоматически не дописываются в существующий файл; неверные значения обрабатываются fallback-логикой плагина при чтении.

Начальная конфигурация примера:

```ini
[SDKExample]
greeting=Hello from Sunward SDK.
```

После редактирования перезапустите модуль/игру: пример загружает настройки при Init. Для каждого компонента используется свой файл рядом с его бинарным модулем: `ScriptHookVI.ini`, `SunwardPerformanceMonitor.ini`, `SunwardSDKExample.ini`. Миграцию старых путей и специальных ключей определяет соответствующий компонент.

## Основные методы Host

Создавайте обёртку из указателя, переданного в Init: `sunward::sdk::Host host(api);`. Сначала проверьте `host.status()`; `operator bool` также проверяет доступность таблицы и ABI. Для каждой операции проверяйте её собственный результат.

| Метод | Назначение и существенный контракт |
|---|---|
| `status()`, `operator bool()` | Проверка указателя, минимального размера и ABI таблицы. |
| `capabilities()`, `supports(mask)` | Чтение объявленных возможностей с проверкой размера таблицы. Наличие capability не отменяет требования к состоянию и потоку вызова. |
| `log(message)` | Передача готовой wide-строки в лог хоста. |
| `monitor_control(enabled)` | Существующий callback управления монитором, со значениями `0/1`. |
| `get_stats(output)` | Перегрузки для `SunwardHookStatsV1` и `SunwardHookStatsV2`; передают реальный размер выделенной структуры. |
| `is_game_thread(result)` | Возвращает статус отдельно от `bool result`; при ошибке результат сбрасывается в `false`. |
| `enqueue_task(task, context, priority)` | Постановка задачи на поток хоста. `SUNWARD_OK` означает, что задача принята в очередь. |
| `register_service(...)`, `call_service(...)` | Регистрация сервиса в Init и синхронный вызов через буферы вызывающей стороны. |
| `input_snapshot(output)` | Копирование доступного снимка ввода в `SunwardInputSnapshotV1`. |
| `query_api(name, major, minimum_minor, output)` | Получение дополнительной таблицы API. Есть raw- и template-перегрузки; template передаёт `sizeof(output)` для обычной копируемой структуры. |
| `module_context()` | Доступ к заимствованному контексту своего модуля для интерфейсов, которым он требуется. |

Отсутствующий optional callback или capability даёт `SUNWARD_UNSUPPORTED`. Остальные статусы хоста проходят без изменения: например, `SUNWARD_NOT_READY`, `SUNWARD_BUSY`, `SUNWARD_WRONG_THREAD` или `SUNWARD_INVALID_ARGUMENT`. C++-исключение из вызываемой функции преобразуется обёрткой в `SUNWARD_INTERNAL_ERROR`.

Читайте выходные структуры только после `SUNWARD_OK`. Для таблицы, полученной через `query_api`, дополнительно проверьте возвращённые размер, версию и нужные function pointers по контракту конкретного API. Template-перегрузка проверяет C++ layout типа и размер буфера; совместимость содержимого определяет сам интерфейс.

## Время жизни, задачи и сервисы

`Host` — заимствованное представление таблицы, полученной в Init. Оно не продлевает жизнь хоста или `module_context`. Сохраняйте его только на время жизни активного модуля; перед завершением Shutdown сбрасывайте представление присваиванием `host = sunward::sdk::Host{};`. Полученные таблицы расширений используют тот же жизненный цикл.

Init, Tick и Shutdown принадлежат потоку владельца Hook. Снимок ввода получайте на этом потоке с живым `module_context`. Для `query_api` и сервисов также требуется активный callback-контекст модуля: регистрация сервиса выполняется в Init, а запросы и синхронные вызовы — из установленного хостом Init/Tick/task/service callback. Успешный вызов `is_game_thread(result)` при `result == true` сам по себе не создаёт такой callback-контекст.

Из своего worker-потока можно ставить задачи в очередь; снимок статистики также допускает чтение с worker-потока, пока host view действителен. Callback задачи выполняется позже, поэтому её `context` должен жить до выполнения или отмены. Контекст сервиса принадлежит плагину. Для этих объектов используйте состояние модуля, а не адрес завершившейся локальной переменной.

При остановке прекратите собственную работу и дождитесь завершения всех своих потоков, затем освободите их состояние и сбросьте host view. Callback-функции плагина должны завершаться без исключений. Хост удаляет принадлежащие модулю сервисы и ожидающие задачи при остановке; это не освобождает память, которой владеет сам плагин.

Файловые операции и создание конфигурации выполняйте в Init, вне DllMain. В Tick и коротких задачах используйте заранее подготовленные настройки. Если Init возвращает ошибку, откатите уже выполненную работу своего модуля перед возвратом.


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

## Guest game integration snapshot (0.4.7)

The host may expose SUNWARD_CAP_GAME_INTEGRATION and the optional
SunwardScriptHostV1::get_game_integration tail. Use
sunward::sdk::Host::game_integration(SunwardGameIntegrationV1&) and check
the returned status before reading it. The snapshot reports the exact guest
PE BLAKE3/CodeView identity, image layout, import counts by resolver
provenance, title-DLL dependency counts, and feature bits for adapters that
actually passed their runtime install/binding checks. It is diagnostic
evidence, not a callable guest function table.

The Hook itself runs on the runtime's guest ORIGIN frame callback. The
SUNWARD_CAP_GAME_THREAD compatibility name denotes the Hook owner callback
thread; it does not certify exclusive ownership of all game simulation state.
Entity, Player and World APIs remain unavailable until their ABI, threading
and object-lifetime contracts are verified.

## Live session health (0.4.8)

Host::get_stats(SunwardHookStatsV3&) requests the complete size-negotiated
ABI-1 statistics tail. On older V1/V2 hosts it returns UNSUPPORTED and clears
the output. Use SunwardHookStatsV2 if the new version is not available.
session_flags distinguish active lifecycle, completed frame observation,
received input and the latest input's availability. Age values are measured
in monotonic milliseconds; SUNWARD_SESSION_AGE_UNKNOWN means no observation.
The snapshot is best-effort, not an atomic simulation-state transaction.
The immutable guest API integration snapshot is intentionally separate.

## Running title version (0.4.9)

SunwardTitleVersionV1 is distinct from legacy SunwardGameIdentityV1.
Host::title_version() reads the optional ABI-1 get_title_version tail.
SUNWARD_TITLE_PACKAGE_VERSION_KNOWN indicates that the package version
matches an exact known guest BLAKE3 and the runtime observed ORIGIN.
SUNWARD_TITLE_VERSION_PACKAGE_CATALOG identifies the source. If that bit
is absent, report UNKNOWN even if the outer executable has a numeric
VERSIONINFO. A missing or older callback is UNSUPPORTED, not permission
to substitute the wrapper version. The query is read-only and available
during the active Hook lifecycle. Schema 3 remains an outer-executable
version gate for existing plugins, not a title-version check.

## Managed module diagnostics (0.4.10)

SUNWARD_CAP_MODULE_DIAGNOSTICS gates Host::module_diagnostics(index, out).
SunwardModuleDiagnosticsV1 includes version, generation, sample age, V2
metrics and independent manifest and PE versions. BUSY means retry later.
Records use current discovery order, and the final snapshot is retained
after shutdown until the next Init. Samples are best-effort, not a live
transaction. Host::copy_diagnostics() copies only read-only callbacks into
caller-owned storage; never module context or mutable callbacks. Join all
readers before host unload. The built-in console uses this shared interface.

## Quick start with SDK 0.4.11

Link Sunward::SDK and include sunward/sdk/sdk.h. A minimal ASI:

    struct MyPlugin {
        int32_t init(sunward::sdk::Host host) {
            host.log_startup(L"MyPlugin");
            return SUNWARD_OK;
        }
        void shutdown(sunward::sdk::Host) {}
    };
    SUNWARD_SDK_PLUGIN(MyPlugin, 0)

For frame work, add void tick(Host, double) and use
SUNWARD_SDK_TICK_PLUGIN(MyPlugin, SUNWARD_CAP_GAME_THREAD).
The mask is checked against the host's advertised capabilities before
Init; individual callbacks still enforce size and active-callback rules.
Create resources in init, not in static constructors/DllMain. A failed
Init return must roll back plugin-owned resources. The host cancels
registered services and pending tasks on failure. Shutdown stops and
joins workers; it is called only after a successful Init. Lifecycle
exceptions reach the host's existing fault/quarantine policy.

### Configuration

    const auto ini = sunward::sdk::configuration::File::adjacent(
        &module_anchor, L"MyPlugin.ini");
    const bool enabled = ini.enabled(L"Main", L"Enabled", true);
    const auto interval = ini.number(L"Main", L"Interval", 250, 10, 5000);
    ini.create_defaults("[Main]\r\nEnabled=1\r\nInterval=250\r\n");

module_anchor must be a static object inside the ASI. Read settings once
during Init. Existing INIs are never overwritten.

### Typed services

    struct Request { int32_t value; };
    struct Reply { int32_t value; };
    int32_t echo(void*, const Request& request, Reply& reply) {
        reply.value = request.value;
        return SUNWARD_OK;
    }
    // Provider, in Init:
    sunward::sdk::Services services(host);
    auto registered = services.publish<Request, Reply, echo>(
        L"example.echo", {1, 0});
    // Consumer, in an active Hook callback:
    Reply result{};
    SunwardServiceVersionV2 negotiated{};
    auto status = services.call(L"example.echo", {1, 0},
        Request{42}, result, &negotiated);

Declare manifest dependencies for consumers. Requests/replies must be
fixed-layout, trivially-copyable records without pointers, handles,
owning objects or STL fields; nested pointer fields cannot be detected
automatically in C++17. Publish during Init; the underlying owner-thread
and callback-scope rules are unchanged. Only a successful matching
major/minor reply is copied to output; otherwise output and negotiated
version are cleared. Older hosts without Services V2 return UNSUPPORTED.
These are inter-plugin services, not private gameplay natives.

The installed SDK includes an independent CMake example in
share/SunwardSDK/examples/standalone. Configure it with the installed SDK
prefix in CMAKE_PREFIX_PATH. ABI 1 and manual exports remain supported.

## Runtime events and console commands (0.4.12)

Use #include <sunward/sdk/sdk.h> and link Sunward::SDK. The former umbrella
header has been removed; compiled ABI-1 plugins remain compatible.

Register during Init:

    sunward::sdk::Events events(host);
    auto status = events.subscribe(SUNWARD_EVENT_SESSION_STARTED |
        SUNWARD_EVENT_INPUT_CHANGED, on_event, this);

    sunward::sdk::Console console(host);
    auto command_status = console.register_command(
        L"example.echo", L"Echo an argument", echo_command, this);

Event signature: void __cdecl on_event(void*, const SunwardRuntimeEventV1*).
The copied event is borrowed for the callback. Kinds: SESSION_STARTED
(first accepted Hook Tick), FRAME_BEGIN (each accepted Tick), INPUT_CHANGED
(first observed input availability or a later transition), SESSION_STOPPING
(before teardown, even if no Tick). Frame indexes count accepted Hook Tick
calls, not rendered frames. Input is a latest-snapshot state, not key
logging; intermediate changes between Tick calls can coalesce. Callbacks run
on the Hook owner thread and may use existing callback-scoped services.
Subscribe only in Init; duplicate callbacks and capacity overflow return BUSY.
There are at most 64 subscriptions and 8 per module.

Command signature: int32_t __cdecl echo_command(void*, const wchar_t* args,
wchar_t* reply, uint32_t reply_capacity). Return a status and write a bounded,
NUL-terminated reply only on success. Use a namespaced ASCII command name
(e.g. example.echo); names are case-insensitive, built-ins cannot be shadowed.
Up to 64 commands and 8 per module. The console lists them in help and Tab.
The UI submits copied text (queue capacity 32); at most four commands run
per Tick. The UI never executes plugin code or holds native pointers. All
registrations belong to the plugin lifetime; callbacks are revoked on fault
or shutdown, and stale pending names cancel instead of invoking old pointers.
Do not block the owner thread. C++ callback exceptions disable the owning
plugin through the existing fault policy. No native access violation safety
is implied.

The runtime event extension is distinct from sunward.game_events, which
continues to return NOT_READY along with Entity, Player, World and Script VM.
Game version and private gameplay ABI are separate facts.

## Game frame context (0.4.13)

Use Sunward SDK:

    sunward::sdk::Game game(host);
    SunwardFrameContextV1 frame{};
    if (game.frame(frame) == SUNWARD_OK) {
        // frame.frame, frame.delta_seconds, frame.phase
        // frame.input_health and frame.input are owned copies.
    }

The sunward.frame extension (1.0) is valid inside owner-thread callbacks
during a Tick only. Without a frame or active callback it returns NOT_READY
on the owner thread; a call from another thread returns WRONG_THREAD.
The context freezes the latest available GameInput adapter snapshot at the
start of Tick. FRAME_END runs after ordinary ASI Tick callbacks and before
the context is cleared. Runtime events 1.1 adds INPUT_SAMPLE (a new
available source timestamp seen since the prior frame) and FRAME_END.
V1 masks and event payload layout are unchanged. The SDK negotiates minor 1
only if these bits are requested. Multiple source samples between frames
coalesce. Reconnect or producer timestamp change establishes a new sample
baseline; no physical key edge or action mapping is inferred.

Use Game::input_health() or SunwardHookStatsV4 for worker-safe aggregates.
Publications counts accepted Runtime-to-Hook copies. Source_samples counts
distinct available timestamp observations, including the first after
unavailability. Age is monotonic time since Hook first saw the current
source timestamp, not input latency. Unavailable input has no key/pad
records or source age. Pad samples are compacted by the existing producer,
not physical slot IDs, and can include adapter-composed values. The SDK does
not synthesize input. Raw input remains available only through the frame
context or existing owner-thread API. The console logs no key/button values.

Game::version() and Game::integration() reuse the verified title/report
interfaces. game_features and evidence_text distinguish observed callbacks,
installed guarded adapters, resolved imports and present export symbols;
none grants access to private gameplay methods or object memory.

## Developer quick reference (0.4.14)

Include <sunward/sdk/sdk.h> and link Sunward::SDK. Game::frame() returns
Result<SunwardFrameContextV1>: test its explicit bool conversion before
using value, and inspect code on failure. Output-parameter overloads remain.

    auto frame = sunward::sdk::Game(host).frame();
    if (frame) {
        sunward::sdk::FrameInput input(frame.value);
        if (input.fresh(100)) {
            auto a = input.key(0x41);
            auto pad_a = input.buttons(0, SUNWARD_PAD_A);
        }
    }

FrameInput owns the copied sample. fresh() compares the age at capture
with a caller-supplied threshold; it is not device latency or a wall-clock
freshness guarantee after storing the result. InputState::held means the
adapter sample contains a matching held record or all requested button
bits. not_reported means absent from the sample, not proof of a physical
release. unknown covers missing, invalid or possibly truncated data. The
producer caps keyboard records at 64 and compacts controller samples;
pad indexes are not persistent identities. pad()/key_record() return
optional copies and never read unused records. No synthetic input or
private game action mapping is provided.

### Member callbacks without manual context casts

    void on_frame(const SunwardRuntimeEventV1& event);
    int32_t info(std::wstring_view args, sunward::sdk::CommandReply& reply);
    void startup();

    // During plugin Init:
    sunward::sdk::Events(host).subscribe<&MyPlugin::on_frame>(
        SUNWARD_EVENT_FRAME_END, *this);
    sunward::sdk::Console(host).register_command<&MyPlugin::info>(
        L"my.info", L"Show information", *this);
    host.enqueue<&MyPlugin::startup>(*this);

The examples/sdk_plugin.cpp shows the complete buildable implementation,
including optional capability checks for older hosts. CommandReply::set()
copies a single bounded string, rejects truncation and embedded NUL, and
returns a Sunward status. Return that status to the console. Arguments and
reply are borrowed only during the callback; the plugin object must live
until deregistration/cancellation. The host still controls thread and
callback scope. Exceptions from member callbacks reach the existing host
fault policy. No ABI or runtime version bump is required.

Host::extension(capability,name,major,minimum_minor,table,&Table::callback...)
centralizes negotiation for C++ extension authors and clears failed output.
Raw Host::query_api and existing ABI-1 calls remain supported. All native
modules must be trusted; these checks are not a memory-safety sandbox.

## Diagnostics and plugin build helper (0.4.15)

Start with [the SDK quickstart](quickstart.md). Diagnostics(host) owns a
copy of read-only callbacks. Construct during Init, then use from a worker
only while the host DLL remains loaded; join workers before unloading.
session() returns SessionHealth with frame_state(), publication_state()
and source_state() (caller-supplied age limits, default 2500 ms).
V3-only hosts return unknown source age instead of inventing a measurement.
The state refers to Hook observations, not rendered frames.

modules(limit=64) copies up to 256 records, checks the generation and
reported discovery count, and returns BUSY instead of mixing generations.
The returned counters are sampled independently of records. An empty
successful result means no modules reported by that count sample.
The records are owned values, not live registry pointers. Retry on a
subsequent diagnostic refresh; never spin on the game thread.

FrameInput::key_fresh and buttons_fresh return unknown when the sample
age at capture is missing or above the given limit (default 100 ms).
Existing key()/buttons() continue to describe the copied sample.

sunward_add_plugin(Target SOURCES plugin.cpp [OUTPUT_NAME Name]) is
available from add_subdirectory(sdk) and find_package(SunwardSDK).
It links Sunward::SDK and configures a Windows ASI MODULE with static
MSVC CRT. The helper does not install the plugin in a running game.
Manual CMake targets and ABI exports remain valid.
