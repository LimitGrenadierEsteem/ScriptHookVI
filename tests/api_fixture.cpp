#include "sunward_script_hook.h"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <thread>

namespace {
const SunwardScriptHostV1* host_api = nullptr;
std::atomic<uint32_t> task_runs{0};
std::atomic<uint32_t> first_order[4]{};
void __cdecl queued_task(void* context) {
    const uint32_t index = task_runs.fetch_add(1, std::memory_order_relaxed);
    if (index < 4)
        first_order[index].store(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(context)),
            std::memory_order_relaxed);
}
int32_t __cdecl echo_service(void*, const void* request, uint32_t request_size,
    void* response, uint32_t response_size) {
    if (!request || !response || request_size != sizeof(int32_t)
        || response_size != sizeof(int32_t)) return SUNWARD_INVALID_ARGUMENT;
    int32_t value = 0;
    std::memcpy(&value, request, sizeof(value));
    value *= 2;
    std::memcpy(response, &value, sizeof(value));
    return SUNWARD_OK;
}
}

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardApiFixtureOrder(uint32_t index) {
    return index < 4 ? first_order[index].load(std::memory_order_relaxed) : UINT32_MAX;
}
extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() {
    return SUNWARD_SCRIPT_ABI;
}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* api) {
    if (!api || api->size < sizeof(*api) || api->abi != SUNWARD_SCRIPT_ABI) return 10;
    const uint64_t required = SUNWARD_CAP_GAME_THREAD | SUNWARD_CAP_TASK_QUEUE
        | SUNWARD_CAP_SERVICES | SUNWARD_CAP_MODULE_PROFILER | SUNWARD_CAP_INPUT;
    if ((api->capabilities & required) != required || !api->is_game_thread
        || !api->enqueue_task || !api->register_service || !api->call_service || !api->get_input_snapshot) return 11;
    const uint64_t unverified = SUNWARD_CAP_ENTITY | SUNWARD_CAP_PLAYER
        | SUNWARD_CAP_WORLD;
    if (api->capabilities & unverified) return 12;
    host_api = api;
    if (api->is_game_thread(api->module_context) != 1) return 13;
    if (api->register_service(api->module_context, L"test.echo", 1, echo_service, nullptr) != SUNWARD_OK)
        return 14;
    SunwardInputSnapshotV1 input{};
    if (api->get_input_snapshot(api->module_context, &input, sizeof(input)) != SUNWARD_NOT_READY)
        return 20;
    if (api->register_service(api->module_context, L"test.echo", 1, echo_service, nullptr) != SUNWARD_BUSY)
        return 15;
    uint32_t version = 0;
    if (api->call_service(api->module_context, L"test.echo", 2, nullptr, 0,
        nullptr, 0, &version) != SUNWARD_NOT_READY) return 16;

    std::atomic<int32_t> worker_status{SUNWARD_OK};
    std::thread worker([&] {
        if (api->is_game_thread(api->module_context) != 0)
            worker_status.store(SUNWARD_INTERNAL_ERROR, std::memory_order_release);
        for (uint32_t i = 0; i < SUNWARD_TASK_QUEUE_CAPACITY; ++i) {
            const uint32_t priority = i < 4 ? i : 0;
            if (api->enqueue_task(api->module_context, queued_task,
                reinterpret_cast<void*>(static_cast<uintptr_t>(i)), priority) != SUNWARD_OK)
                worker_status.store(SUNWARD_INTERNAL_ERROR, std::memory_order_release);
        }
    });
    worker.join();
    if (worker_status.load(std::memory_order_acquire) != SUNWARD_OK) return 17;
    if (api->enqueue_task(api->module_context, queued_task, nullptr, 0) != SUNWARD_BUSY)
        return 18;
    return SUNWARD_OK;
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double) {
    int32_t request = 7, response = 0;
    uint32_t version = 0;
    const auto status = host_api->call_service(host_api->module_context, L"test.echo", 1,
        &request, sizeof(request), &response, sizeof(response), &version);
    if (status != SUNWARD_OK || version != 1 || response != 14)
        throw std::runtime_error("service call contract failed");
    constexpr uint64_t guard_value=0xD1A60057C0FFEE42ull;
    struct GuardedInput { SunwardInputSnapshotV1 v1{}; uint64_t guard=guard_value; } snapshot;
    auto& input=snapshot.v1;
    if (host_api->get_input_snapshot(host_api->module_context, &input, sizeof(input)) != SUNWARD_OK
        || input.size != sizeof(input) || input.version != 1 || snapshot.guard != guard_value
        || input.available != 1 || input.connected_pads != 1 || input.key_count != 1
        || input.pads[0].buttons != 0x55 || input.keys[0].virtual_key != 0x41
        || input.pads[1].buttons != 0 || input.keys[1].virtual_key != 0 || input.reserved != 0)
        throw std::runtime_error("input snapshot contract failed");
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() {
    host_api = nullptr;
}
