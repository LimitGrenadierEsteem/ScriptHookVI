#include "sunward_script_hook.h"
#include <atomic>
#include <cstddef>

namespace {
// Test-only counter ABI, shared by index with init_fault_probe.cpp.
enum Counter : uint32_t { InitCalls, ShutdownCalls, TickCalls, TaskCalls, ServiceCalls, Errors, CounterCount };
std::atomic<uint64_t> counters[CounterCount]{};
const SunwardScriptHostV1* host_api = nullptr;
constexpr wchar_t service_name[] = L"test.init_fault";

void check(bool condition) {
    if (!condition) counters[Errors].fetch_add(1, std::memory_order_relaxed);
}

void __cdecl queued_task(void*) {
    counters[TaskCalls].fetch_add(1, std::memory_order_relaxed);
}

int32_t __cdecl throwing_service(void*, const void*, uint32_t, void*, uint32_t) {
    counters[ServiceCalls].fetch_add(1, std::memory_order_relaxed);
    throw 17; // Deliberate C++ fault; the host must revoke this initializing module.
}
}

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() {
    return SUNWARD_SCRIPT_ABI;
}

extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* host) {
    counters[InitCalls].fetch_add(1, std::memory_order_relaxed);
    const size_t required = offsetof(SunwardScriptHostV1, call_service) + sizeof(host->call_service);
    if (!host || host->size < required || host->abi != SUNWARD_SCRIPT_ABI ||
        !host->is_game_thread || !host->enqueue_task || !host->register_service || !host->call_service) {
        check(false);
        return SUNWARD_INVALID_ARGUMENT;
    }
    host_api = host;
    check(host->is_game_thread(host->module_context) == 1);
    if (host->register_service(host->module_context, service_name, 1, &throwing_service, nullptr) != SUNWARD_OK ||
        host->enqueue_task(host->module_context, &queued_task, nullptr, 0) != SUNWARD_OK) {
        check(false);
        return SUNWARD_INTERNAL_ERROR;
    }

    uint32_t actual_version = 0;
    check(host->call_service(host->module_context, service_name, 1,
                            nullptr, 0, nullptr, 0, &actual_version) == SUNWARD_INTERNAL_ERROR);
    check(actual_version == 1);
    check(host->enqueue_task(host->module_context, &queued_task, nullptr, 0) == SUNWARD_NOT_READY);

    // Returning OK must not reactivate a module whose own service just faulted.
    // Since Init returned OK, the host still owes this module exactly one Shutdown.
    return SUNWARD_OK;
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double) {
    counters[TickCalls].fetch_add(1, std::memory_order_relaxed);
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() {
    counters[ShutdownCalls].fetch_add(1, std::memory_order_relaxed);
    check(host_api != nullptr);
    if (!host_api) return;
    check(host_api->is_game_thread(host_api->module_context) == 1);
    check(host_api->enqueue_task(host_api->module_context, &queued_task, nullptr, 0) == SUNWARD_NOT_READY);
    uint32_t actual_version = 99;
    check(host_api->call_service(host_api->module_context, service_name, 1,
                                nullptr, 0, nullptr, 0, &actual_version) == SUNWARD_NOT_READY);
    check(actual_version == 0);
    host_api = nullptr;
}

extern "C" __declspec(dllexport) uint64_t __cdecl SunwardInitFaultReadCounter(uint32_t index) {
    return index < CounterCount ? counters[index].load(std::memory_order_relaxed) : UINT64_MAX;
}
