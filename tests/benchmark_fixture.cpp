#include "sunward_script_hook.h"
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <cwchar>

namespace {
enum Counter : uint32_t { Ticks, Attempted, Accepted, Busy, Executed, Services, Errors, CounterCount };
std::atomic<uint64_t> counters[CounterCount]{};
const SunwardScriptHostV1* host_api = nullptr;
bool mixed = false;
std::atomic<bool> submitting{true};
wchar_t service_name[64]{};
int module_anchor = 0;

void add(Counter counter) {
    counters[counter].fetch_add(1, std::memory_order_relaxed);
}

void __cdecl task(void*) {
    if (!host_api || host_api->is_game_thread(host_api->module_context) != 1) add(Errors);
    add(Executed);
}

int32_t __cdecl echo(void*, const void* request, uint32_t request_size,
                     void* response, uint32_t response_size) {
    if (!request || !response || request_size != sizeof(uint64_t) ||
        response_size != sizeof(uint64_t)) return SUNWARD_INVALID_ARGUMENT;
    std::memcpy(response, request, sizeof(uint64_t));
    return SUNWARD_OK;
}

bool make_service_name() {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&module_anchor), &module)) return false;
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return false;
    const auto slash = std::wcsrchr(path, L'\\');
    const auto basename = slash ? slash + 1 : path;
    const int written = std::swprintf(service_name, sizeof(service_name) / sizeof(wchar_t),
                                     L"benchmark.%ls", basename);
    return written > 0 && static_cast<size_t>(written) < sizeof(service_name) / sizeof(wchar_t);
}
}

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() {
    return SUNWARD_SCRIPT_ABI;
}

extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* host) {
    for (auto& counter : counters) counter.store(0, std::memory_order_relaxed);
    submitting.store(true, std::memory_order_relaxed);
    host_api = host;
    wchar_t mode[2]{};
    mixed = GetEnvironmentVariableW(L"SUNWARD_TEST_BENCHMARK_MIXED", mode, 2) == 1 && mode[0] == L'1';
    if (!mixed) return SUNWARD_OK;

    const size_t required = offsetof(SunwardScriptHostV1, call_service) + sizeof(host->call_service);
    if (!host || host->abi != SUNWARD_SCRIPT_ABI || host->size < required ||
        !host->is_game_thread || !host->enqueue_task || !host->register_service ||
        !host->call_service || !make_service_name()) return SUNWARD_INVALID_ARGUMENT;
    return host->register_service(host->module_context, service_name, 1, &echo, nullptr);
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double) {
    add(Ticks);
    if (!mixed) return;

    if (submitting.load(std::memory_order_relaxed)) {
        add(Attempted);
        const int32_t status = host_api->enqueue_task(host_api->module_context, &task, nullptr, 0);
        if (status == SUNWARD_OK) add(Accepted);
        else if (status == SUNWARD_BUSY) add(Busy);
        else add(Errors);
    }

    const uint64_t request = counters[Ticks].load(std::memory_order_relaxed);
    uint64_t response = 0;
    uint32_t actual_version = 0;
    const int32_t status = host_api->call_service(host_api->module_context, service_name, 1,
                                                &request, sizeof(request), &response, sizeof(response),
                                                &actual_version);
    if (status == SUNWARD_OK && response == request && actual_version == 1) add(Services);
    else add(Errors);
}

extern "C" __declspec(dllexport) int32_t __cdecl SunwardBenchmarkReadCounters(uint64_t* out, uint32_t count) {
    if (!out || count != CounterCount) return SUNWARD_INVALID_ARGUMENT;
    for (uint32_t i = 0; i < CounterCount; ++i) out[i] = counters[i].load(std::memory_order_relaxed);
    return SUNWARD_OK;
}

extern "C" __declspec(dllexport) void __cdecl SunwardBenchmarkStopSubmissions() {
    submitting.store(false, std::memory_order_relaxed);
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() {
    host_api = nullptr;
}
