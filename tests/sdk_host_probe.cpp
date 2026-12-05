#include <sunward/sdk/host.h>
#include "sunward_monitor.h"
#include <cstring>
#include <cwchar>
#include <iostream>
#include <stdexcept>

namespace {
using sunward::sdk::Host;
unsigned checks = 0, calls = 0;
bool throwing = false;
int module_token = 0, work_token = 0;
int32_t callback_result = SUNWARD_OK, game_thread_value = 1;
SunwardTaskFn saved_task = nullptr;
void* saved_context = nullptr;
#define REQUIRE(value) do { ++checks; if (!(value)) throw std::runtime_error("SDK host: " #value); } while (0)

void enter(void* context) {
    ++calls;
    REQUIRE(context == &module_token);
    if (throwing) throw std::runtime_error("intentional callback exception");
}
void __cdecl log(const wchar_t* message) {
    enter(&module_token);
    REQUIRE(std::wcscmp(message, L"hello") == 0);
}
int32_t __cdecl toggle(uint32_t enabled) {
    enter(&module_token);
    REQUIRE(enabled <= 1);
    saved_context = enabled ? &work_token : nullptr;
    return callback_result;
}
int32_t __cdecl stats(SunwardHookStatsV1* output, uint32_t size) {
    enter(&module_token);
    REQUIRE(output && (size == sizeof(*output) || size == sizeof(SunwardHookStatsV2) || size == sizeof(SunwardHookStatsV3)));
    output->size = size==sizeof(SunwardHookStatsV3)?sizeof(SunwardHookStatsV2):size;
    output->abi = SUNWARD_SCRIPT_ABI;
    return callback_result;
}
int32_t __cdecl game_thread(void* context) { enter(context); return game_thread_value; }
void __cdecl task(void* context) { REQUIRE(context == &work_token); }
int32_t __cdecl enqueue(void* context, SunwardTaskFn fn, void* work, uint32_t priority) {
    enter(context);
    REQUIRE(fn == task && work == &work_token && priority == 3);
    saved_task = fn; saved_context = work;
    return callback_result;
}
int32_t __cdecl service(void*, const void*, uint32_t, void*, uint32_t) { return SUNWARD_OK; }
int32_t __cdecl register_service(void* context, const wchar_t* name, uint32_t version,
    SunwardServiceFn fn, void* work) {
    enter(context);
    REQUIRE(std::wcscmp(name, L"example.echo") == 0 && version == 2 && fn == service && work == &work_token);
    return callback_result;
}
int32_t __cdecl call_service(void* context, const wchar_t* name, uint32_t minimum,
    const void* request, uint32_t request_size, void* response, uint32_t response_size, uint32_t* actual) {
    enter(context);
    REQUIRE(std::wcscmp(name, L"example.echo") == 0 && minimum == 2);
    REQUIRE(request && response && request_size == sizeof(int) && response_size == sizeof(int));
    *static_cast<int*>(response) = *static_cast<const int*>(request) + 1;
    if (actual) *actual = 2;
    return callback_result;
}
int32_t __cdecl input(void* context, SunwardInputSnapshotV1* output, uint32_t size) {
    enter(context);
    REQUIRE(output && size == sizeof(*output));
    output->size = size; output->version = 1; output->available = 1;
    return callback_result;
}
int32_t __cdecl apply_monitor(void*, const SunwardMonitorSettingsV1*, uint32_t) { return SUNWARD_OK; }
int32_t __cdecl query(void* context, const wchar_t* name, uint32_t major, uint32_t minor,
    void* output, uint32_t size) {
    enter(context);
    REQUIRE(std::wcscmp(name, SUNWARD_MONITOR_API_NAME) == 0 && major == 1 && minor == 0);
    REQUIRE(output && size == sizeof(SunwardMonitorApiV1));
    const SunwardMonitorApiV1 table{sizeof(table), 1, 0, 0, apply_monitor};
    if (callback_result == SUNWARD_OK) std::memcpy(output, &table, sizeof(table));
    return callback_result;
}
SunwardScriptHostV1 api() {
    return {sizeof(SunwardScriptHostV1), SUNWARD_SCRIPT_ABI, log, toggle, stats,
        &module_token, SUNWARD_CAP_GAME_THREAD | SUNWARD_CAP_TASK_QUEUE | SUNWARD_CAP_SERVICES
            | SUNWARD_CAP_INPUT | SUNWARD_CAP_EXTENSIONS,
        game_thread, enqueue, register_service, call_service, input, query};
}
}

int main() {
    try {
        Host absent;
        REQUIRE(absent.require_size(sizeof(SunwardScriptHostV1)) == SUNWARD_NOT_READY);
        REQUIRE(absent.status() == SUNWARD_NOT_READY && !absent);
        REQUIRE(absent.log(L"hello") == SUNWARD_NOT_READY && !absent.module_context());
        REQUIRE(!absent.supports(0));
        auto table = api();
        Host host(&table);
        REQUIRE(host.require_size(sizeof(table)) == SUNWARD_OK);
        REQUIRE(host.require_size(sizeof(table) + 1) == SUNWARD_INVALID_ARGUMENT);
        REQUIRE(host.status() == SUNWARD_OK && host && host.module_context() == &module_token);
        table.size = 4;
        REQUIRE(host.status() == SUNWARD_INVALID_ARGUMENT);
        table.size = sizeof(table); table.abi = SUNWARD_SCRIPT_ABI + 1;
        REQUIRE(host.log(L"hello") == SUNWARD_UNSUPPORTED && calls == 0);
        table.abi = SUNWARD_SCRIPT_ABI;

        table.size = offsetof(SunwardScriptHostV1, log) + sizeof(table.log) - 1;
        REQUIRE(host.log(L"hello") == SUNWARD_UNSUPPORTED && calls == 0);
        ++table.size;
        REQUIRE(host.log(L"hello") == SUNWARD_OK && calls == 1);
        REQUIRE(host.capabilities() == 0 && host.module_context() == nullptr);
        bool on_game_thread = true;
        REQUIRE(host.is_game_thread(on_game_thread) == SUNWARD_UNSUPPORTED && !on_game_thread);
        REQUIRE(host.enqueue_task(task, &work_token, 3) == SUNWARD_UNSUPPORTED);
        table.size = sizeof(table);
        REQUIRE(host.log(nullptr) == SUNWARD_INVALID_ARGUMENT);
        REQUIRE(host.monitor_control(true) == SUNWARD_OK && saved_context == &work_token);
        REQUIRE(host.monitor_control(false) == SUNWARD_OK && saved_context == nullptr);
        SunwardHookStatsV1 v1{}; SunwardHookStatsV2 v2{};
        REQUIRE(host.get_stats(v1) == SUNWARD_OK && v1.size == sizeof(v1));
        REQUIRE(host.get_stats(v2) == SUNWARD_OK && v2.v1.size == sizeof(v2));
        SunwardHookStatsV3 v3{};
        REQUIRE(host.get_stats(v3)==SUNWARD_UNSUPPORTED && v3.v2.v1.size==0);
        SunwardTitleVersionV1 title{};
        REQUIRE(host.title_version(title)==SUNWARD_UNSUPPORTED && title.size==0);
        SunwardModuleDiagnosticsV1 module{};
        REQUIRE(host.module_diagnostics(0,module)==SUNWARD_UNSUPPORTED && module.size==0);
        SunwardScriptHostV1 diagnostic{};
        REQUIRE(host.copy_diagnostics(diagnostic)==SUNWARD_OK);
        REQUIRE(diagnostic.get_stats && !diagnostic.module_context && !diagnostic.enqueue_task
            && !diagnostic.register_service && !diagnostic.query_api && !diagnostic.get_module_diagnostics);
        REQUIRE(diagnostic.capabilities==0);
        REQUIRE(host.is_game_thread(on_game_thread) == SUNWARD_OK && on_game_thread);
        game_thread_value = 0;
        REQUIRE(host.is_game_thread(on_game_thread) == SUNWARD_OK && !on_game_thread);
        game_thread_value = 2;
        REQUIRE(host.is_game_thread(on_game_thread) == SUNWARD_INTERNAL_ERROR && !on_game_thread);
        game_thread_value = 1;
        REQUIRE(host.enqueue_task(task, &work_token, 3) == SUNWARD_OK);
        REQUIRE(saved_task == task && saved_context == &work_token);
        saved_task(saved_context);
        REQUIRE(host.register_service(L"example.echo", 2, service, &work_token) == SUNWARD_OK);
        int request = 41, response = 0; uint32_t actual = 0;
        REQUIRE(host.call_service(L"example.echo", 2, &request, sizeof(request), &response, sizeof(response), &actual) == SUNWARD_OK);
        REQUIRE(response == 42 && actual == 2);
        SunwardInputSnapshotV1 snapshot{};
        REQUIRE(host.input_snapshot(snapshot) == SUNWARD_OK && snapshot.available == 1);
        struct GuardedTable { SunwardMonitorApiV1 api{}; uint64_t guard = 0xC0FFEE; } extension;
        REQUIRE(host.query_api(SUNWARD_MONITOR_API_NAME, 1, 0, extension.api) == SUNWARD_OK);
        REQUIRE(extension.api.configure == apply_monitor && extension.guard == 0xC0FFEE);

        // A non-null tail callback never authorizes reading past advertised size.
        const auto previous_calls = calls;
        table.size = offsetof(SunwardScriptHostV1, query_api) + sizeof(table.query_api) - 1;
        REQUIRE(host.query_api(SUNWARD_MONITOR_API_NAME, 1, 0, extension.api) == SUNWARD_UNSUPPORTED);
        REQUIRE(calls == previous_calls);
        REQUIRE(host.input_snapshot(snapshot) == SUNWARD_OK); // Earlier complete field still works.
        table.size = sizeof(table);
        table.capabilities = 0;
        const auto no_capability_calls = calls;
        REQUIRE(host.enqueue_task(task, &work_token, 3) == SUNWARD_UNSUPPORTED);
        REQUIRE(host.register_service(L"example.echo", 2, service, &work_token) == SUNWARD_UNSUPPORTED);
        REQUIRE(host.input_snapshot(snapshot) == SUNWARD_UNSUPPORTED);
        REQUIRE(host.query_api(SUNWARD_MONITOR_API_NAME, 1, 0, extension.api) == SUNWARD_UNSUPPORTED);
        REQUIRE(calls == no_capability_calls);
        table = api(); table.query_api = nullptr;
        REQUIRE(host.query_api(SUNWARD_MONITOR_API_NAME, 1, 0, extension.api) == SUNWARD_UNSUPPORTED);
        table = api();
        for (int32_t result : {SUNWARD_INVALID_ARGUMENT, SUNWARD_WRONG_THREAD, SUNWARD_BUSY,
                SUNWARD_IO_ERROR, SUNWARD_NOT_READY, SUNWARD_INTERNAL_ERROR, SUNWARD_UNSUPPORTED}) {
            callback_result = result;
            REQUIRE(host.enqueue_task(task, &work_token, 3) == result);
            REQUIRE(host.query_api(SUNWARD_MONITOR_API_NAME, 1, 0, extension.api) == result);
        }
        callback_result = SUNWARD_OK;
        throwing = true;
        REQUIRE(host.log(L"hello") == SUNWARD_INTERNAL_ERROR);
        REQUIRE(host.enqueue_task(task, &work_token, 3) == SUNWARD_INTERNAL_ERROR);
        REQUIRE(host.is_game_thread(on_game_thread) == SUNWARD_INTERNAL_ERROR && !on_game_thread);
        throwing = false;
        REQUIRE(host.log(L"hello") == SUNWARD_OK); // No exception state retained.
        host = Host{};
        REQUIRE(host.status() == SUNWARD_NOT_READY && !host.module_context());
        std::cout << "SDK borrowed host: ABI/short-table gates, optional callbacks, typed forwarding and exception boundary PASS ("
            << checks << " assertions)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
