#include "sunward_monitor.h"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <thread>

namespace {
SunwardScriptHostV1 host{};
SunwardMonitorApiV1 monitor{};
SunwardMonitorSettingsV1* borrowed = nullptr;
int32_t expected = SUNWARD_UNSUPPORTED;
int32_t shutdown_status = SUNWARD_INTERNAL_ERROR;
uint32_t failure_line = 0;
constexpr uint64_t guard_value = 0x4D4F4E49544F5231ull;

SunwardMonitorSettingsV1 defaults() {
    return {sizeof(SunwardMonitorSettingsV1), SUNWARD_MONITOR_SETTINGS_VERSION,
        SUNWARD_MONITOR_DETAILED, SUNWARD_MONITOR_RIGHT};
}
int32_t fail(uint32_t line) {
    failure_line = line;
    return SUNWARD_INTERNAL_ERROR;
}
int32_t apply(SunwardMonitorSettingsV1& settings) {
    borrowed = &settings;
    const auto result = monitor.configure(host.module_context, &settings, sizeof(settings));
    borrowed = nullptr;
    return result;
}
}

#define REQUIRE(x) do { if (!(x)) return fail(__LINE__); } while (0)

extern "C" __declspec(dllexport) void __cdecl SunwardMonitorFixturePrepare(int32_t result) {
    host = {};
    monitor = {};
    borrowed = nullptr;
    expected = result;
    failure_line = 0;
    shutdown_status = SUNWARD_INTERNAL_ERROR;
}
extern "C" __declspec(dllexport) uint32_t __cdecl SunwardMonitorFixtureFailure() {
    return failure_line;
}
extern "C" __declspec(dllexport) SunwardMonitorSettingsV1* __cdecl SunwardMonitorFixtureBorrowed() {
    return borrowed;
}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardMonitorFixtureReenter() {
    auto settings = defaults();
    return monitor.configure(host.module_context, &settings, sizeof(settings));
}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardMonitorFixtureOutside(uint32_t query) {
    if (query) {
        SunwardMonitorApiV1 table{};
        return host.query_api(host.module_context, SUNWARD_MONITOR_API_NAME,
            1, 0, &table, sizeof(table));
    }
    return SunwardMonitorFixtureReenter();
}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardMonitorFixtureShutdownStatus() {
    return shutdown_status;
}
extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() {
    return SUNWARD_SCRIPT_ABI;
}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* api) {
    REQUIRE(api && api->size >= sizeof(*api) && api->abi == SUNWARD_SCRIPT_ABI);
    REQUIRE((api->capabilities & SUNWARD_CAP_EXTENSIONS) && api->query_api);
    host = *api;
    struct GuardedTable { SunwardMonitorApiV1 table; uint64_t guard; } output;
    std::memset(&output, 0xA5, sizeof(output));
    output.guard = guard_value;
    const auto before = output;
    auto query = [&](void* context, uint32_t major, uint32_t minor, uint32_t size) {
        return host.query_api(context, SUNWARD_MONITOR_API_NAME, major, minor,
            &output.table, size);
    };
    REQUIRE(query(host.module_context, 2, 0, sizeof(output)) == SUNWARD_UNSUPPORTED);
    REQUIRE(query(host.module_context, 1, 1, sizeof(output)) == SUNWARD_UNSUPPORTED);
    REQUIRE(query(host.module_context, 0, 0, sizeof(output)) == SUNWARD_INVALID_ARGUMENT);
    REQUIRE(query(host.module_context, 1, 0, sizeof(monitor) - 1) == SUNWARD_INVALID_ARGUMENT);
    REQUIRE(host.query_api(host.module_context, SUNWARD_MONITOR_API_NAME,
        1, 0, nullptr, sizeof(monitor)) == SUNWARD_INVALID_ARGUMENT);
    auto* foreign = reinterpret_cast<void*>(std::uintptr_t{1});
    REQUIRE(query(foreign, 1, 0, sizeof(output)) == SUNWARD_NOT_READY);
    REQUIRE(query(nullptr, 1, 0, sizeof(output)) == SUNWARD_NOT_READY);
    REQUIRE(std::memcmp(&before, &output, sizeof(output)) == 0);
    REQUIRE(query(host.module_context, 1, 0, sizeof(output)) == SUNWARD_OK);
    monitor = output.table;
    REQUIRE(monitor.size == sizeof(monitor) && monitor.major == 1 && monitor.minor == 0);
    REQUIRE(monitor.reserved == 0 && monitor.configure && output.guard == guard_value);

    auto settings = defaults();
    REQUIRE(monitor.configure(nullptr, &settings, sizeof(settings)) == SUNWARD_NOT_READY);
    REQUIRE(monitor.configure(foreign, &settings, sizeof(settings)) == SUNWARD_NOT_READY);
    REQUIRE(monitor.configure(host.module_context, nullptr, sizeof(settings)) == SUNWARD_INVALID_ARGUMENT);
    for (uint32_t size : {0u, 15u, 17u, UINT32_MAX})
        REQUIRE(monitor.configure(host.module_context, &settings, size) == SUNWARD_INVALID_ARGUMENT);
    for (uint32_t size : {0u, 15u, 17u, UINT32_MAX}) {
        settings = defaults(); settings.size = size;
        REQUIRE(apply(settings) == SUNWARD_INVALID_ARGUMENT);
    }
    for (uint32_t version : {0u, 2u, UINT32_MAX}) {
        settings = defaults(); settings.version = version;
        REQUIRE(apply(settings) == SUNWARD_INVALID_ARGUMENT);
    }
    for (uint32_t detail : {3u, UINT32_MAX}) {
        settings = defaults(); settings.detail_level = detail;
        REQUIRE(apply(settings) == SUNWARD_INVALID_ARGUMENT);
    }
    for (uint32_t side : {2u, UINT32_MAX}) {
        settings = defaults(); settings.dock_side = side;
        REQUIRE(apply(settings) == SUNWARD_INVALID_ARGUMENT);
    }
    settings = defaults();
    std::atomic<int32_t> worker_apply{SUNWARD_OK}, worker_query{SUNWARD_OK};
    std::thread worker([&] {
        worker_apply.store(monitor.configure(host.module_context, &settings, sizeof(settings)));
        SunwardMonitorApiV1 table{};
        worker_query.store(host.query_api(host.module_context, SUNWARD_MONITOR_API_NAME,
            1, 0, &table, sizeof(table)));
    });
    worker.join();
    REQUIRE(worker_apply.load() == SUNWARD_WRONG_THREAD);
    REQUIRE(worker_query.load() == SUNWARD_WRONG_THREAD);

    for (uint32_t detail = SUNWARD_MONITOR_BASIC; detail <= SUNWARD_MONITOR_DETAILED; ++detail) {
        for (uint32_t side = SUNWARD_MONITOR_LEFT; side <= SUNWARD_MONITOR_RIGHT; ++side) {
            settings = defaults(); settings.detail_level = detail; settings.dock_side = side;
            REQUIRE(apply(settings) == expected);
        }
    }
    if (expected == SUNWARD_UNSUPPORTED) {
        REQUIRE(host.monitor_control);
        REQUIRE(host.monitor_control(1) == SUNWARD_OK);
        REQUIRE(host.monitor_control(0) == SUNWARD_OK);
    }
    return SUNWARD_OK;
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() {
    // The host revokes the module before dispatching Shutdown.
    auto settings = defaults();
    shutdown_status = monitor.configure(host.module_context, &settings, sizeof(settings));
    borrowed = nullptr;
}
