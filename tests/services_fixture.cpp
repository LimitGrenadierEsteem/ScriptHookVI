#include "sunward_extensions.h"
#include <sunward/sdk/services.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace {
SunwardScriptHostV1 host{};
SunwardServicesApiV1 services{};
std::atomic<uint32_t> failures{0};
bool fault_requested = false;
uint32_t frames = 0;
const int32_t value_one = 11, value_two = 22, value_legacy = 33;
void check(bool value) { if (!value) failures.fetch_add(1); }
int32_t call(const wchar_t* name, uint32_t major, uint32_t minor, int32_t* result = nullptr) {
    return services.call_service(host.module_context, name, major, minor,
        nullptr, 0, result, result ? sizeof(*result) : 0, nullptr);
}
int32_t __cdecl echo(void* context, const void*, uint32_t request_size,
    void* response, uint32_t response_size) {
    if (request_size != 0 || !response || response_size != sizeof(int32_t))
        return SUNWARD_INVALID_ARGUMENT;
    std::memcpy(response, context, sizeof(int32_t));
    return SUNWARD_OK;
}
int32_t __cdecl cycle(void*, const void*, uint32_t, void*, uint32_t) {
#ifdef SERVICE_PROVIDER
    return call(L"test.consumer.cycle", 1, 0);
#else
    return call(L"test.provider.cycle", 1, 0);
#endif
}
int32_t __cdecl reenter(void*, const void*, uint32_t, void*, uint32_t) {
    return SunwardHookShutdown();
}
int32_t __cdecl fail_service(void*, const void*, uint32_t, void*, uint32_t) { throw 7; }
struct TypedRequest { int32_t value; };
struct TypedReply { int32_t value; };
int32_t typed_echo(void*, const TypedRequest& in, TypedReply& out) {
    if(in.value<0||in.value==INT32_MAX)return SUNWARD_INVALID_ARGUMENT;
    out.value=in.value+1;
    return SUNWARD_OK;
}
void check_query_contract() {
    struct Output { SunwardServicesApiV1 table; uint64_t guard; } out{};
    out.guard = 0xC0FFEE1234567890ull;
    check(host.query_api(host.module_context, SUNWARD_SERVICES_API_NAME,
        1, 0, &out.table, sizeof(out.table)) == SUNWARD_OK);
    check(out.guard == 0xC0FFEE1234567890ull);
    check(out.table.header.size == sizeof(out.table) && out.table.header.major == 1
        && out.table.header.minor == 0 && out.table.header.reserved == 0);
    services = out.table;
    const auto saved = out.table;
    check(host.query_api(host.module_context, SUNWARD_SERVICES_API_NAME,
        1, 0, &out.table, sizeof(out.table) - 1) == SUNWARD_INVALID_ARGUMENT);
    check(std::memcmp(&saved, &out.table, sizeof(saved)) == 0);
    check(host.query_api(host.module_context, SUNWARD_SERVICES_API_NAME,
        2, 0, &out.table, sizeof(out.table)) == SUNWARD_UNSUPPORTED);
    check(host.query_api(host.module_context, SUNWARD_SERVICES_API_NAME,
        1, 1, &out.table, sizeof(out.table)) == SUNWARD_UNSUPPORTED);
    check(host.query_api(host.module_context, L"unknown.feature",
        1, 0, &out.table, sizeof(out.table)) == SUNWARD_UNSUPPORTED);
    for (const auto* name : {SUNWARD_ENTITY_API_NAME, SUNWARD_PLAYER_API_NAME, SUNWARD_WORLD_API_NAME, SUNWARD_SCRIPT_VM_API_NAME, SUNWARD_GAME_EVENTS_API_NAME})
        check(host.query_api(host.module_context, name, 1, 0, &out.table,
            sizeof(out.table)) == SUNWARD_NOT_READY);
    check((host.capabilities & (SUNWARD_CAP_ENTITY | SUNWARD_CAP_PLAYER | SUNWARD_CAP_WORLD | SUNWARD_CAP_SCRIPT_VM | SUNWARD_CAP_GAME_EVENTS)) == 0);
    check(host.query_api(reinterpret_cast<void*>(uintptr_t{1}), SUNWARD_SERVICES_API_NAME,
        1, 0, &out.table, sizeof(out.table)) == SUNWARD_NOT_READY);
}
}

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() { return SUNWARD_SCRIPT_ABI; }
extern "C" __declspec(dllexport) uint32_t __cdecl SunwardServiceFixtureFailures() { return failures.load(); }
extern "C" __declspec(dllexport) void __cdecl SunwardServiceFixtureArmFault() { fault_requested = true; }
extern "C" __declspec(dllexport) int32_t __cdecl SunwardServiceFixtureOutside() {
    return call(L"test.versioned", 1, 0);
}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* input) {
    if (!input || input->size < offsetof(SunwardScriptHostV1, query_api) + sizeof(input->query_api)
        || input->abi != SUNWARD_SCRIPT_ABI || !input->query_api) return SUNWARD_INVALID_ARGUMENT;
    host = *input;
    failures.store(0); frames = 0; fault_requested = false;
    check_query_contract();
    if (!services.register_service || !services.call_service) return SUNWARD_NOT_READY;
#ifdef SERVICE_PROVIDER
    const sunward::sdk::Services typed{sunward::sdk::Host(input)};
    check(typed.publish<TypedRequest,TypedReply,typed_echo>(L"test.typed",{1,2})==SUNWARD_OK);
    check(services.register_service(host.module_context, L"test.versioned", {1, 3}, echo,
        const_cast<int32_t*>(&value_one)) == SUNWARD_OK);
    check(services.register_service(host.module_context, L"test.versioned", {2, 0}, echo,
        const_cast<int32_t*>(&value_two)) == SUNWARD_OK);
    check(services.register_service(host.module_context, L"test.versioned", {1, 4}, echo,
        const_cast<int32_t*>(&value_one)) == SUNWARD_BUSY);
    check(services.register_service(host.module_context, L"test.versioned", {0, 0}, echo,
        const_cast<int32_t*>(&value_one)) == SUNWARD_INVALID_ARGUMENT);
    check(host.register_service(host.module_context, L"test.versioned", 7, echo,
        const_cast<int32_t*>(&value_legacy)) == SUNWARD_OK);
    check(services.register_service(host.module_context, L"test.provider.cycle", {1, 0}, cycle, nullptr) == SUNWARD_OK);
    check(services.register_service(host.module_context, L"test.reenter", {1, 0}, reenter, nullptr) == SUNWARD_OK);
    check(services.register_service(host.module_context, L"test.fault", {1, 0}, fail_service, nullptr) == SUNWARD_OK);
#else
    check(services.register_service(host.module_context, L"test.consumer.cycle", {1, 0}, cycle, nullptr) == SUNWARD_OK);
#endif
    return failures.load() == 0 ? SUNWARD_OK : SUNWARD_INTERNAL_ERROR;
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double) {
    if (frames++ != 0) return;
#ifndef SERVICE_PROVIDER
    const sunward::sdk::Services typed{sunward::sdk::Host(&host)};
    TypedReply reply{99};
    SunwardServiceVersionV2 typed_version{};
    check(typed.call(L"test.typed",{1,1},TypedRequest{41},reply,&typed_version)==SUNWARD_OK);
    check(reply.value==42 && typed_version.major==1 && typed_version.minor==2);
    check(typed.call(L"test.typed",{1,1},TypedRequest{-1},reply,&typed_version)==SUNWARD_INVALID_ARGUMENT);
    check(reply.value==0 && typed_version.major==0);
    check(typed.call(L"test.typed",{2,0},TypedRequest{41},reply)==SUNWARD_NOT_READY);
    int32_t result = 0;
    SunwardServiceVersionV2 actual{};
    check(services.call_service(host.module_context, L"test.versioned", 1, 2,
        nullptr, 0, &result, sizeof(result), &actual) == SUNWARD_OK);
    check(result == 11 && actual.major == 1 && actual.minor == 3);
    check(call(L"test.versioned", 2, 0, &result) == SUNWARD_OK && result == 22);
    check(call(L"test.versioned", 3, 0, &result) == SUNWARD_NOT_READY);
    check(call(L"test.versioned", 1, 4, &result) == SUNWARD_NOT_READY);
    uint32_t legacy = 0;
    check(host.call_service(host.module_context, L"test.versioned", 7,
        nullptr, 0, &result, sizeof(result), &legacy) == SUNWARD_OK);
    check(result == 33 && legacy == 7);
    check(call(L"test.provider.cycle", 1, 0) == SUNWARD_BUSY);
    check(call(L"test.reenter", 1, 0) == SUNWARD_BUSY);
    check(services.register_service(host.module_context, L"test.late", {1, 0}, cycle, nullptr) == SUNWARD_NOT_READY);
    check(services.call_service(reinterpret_cast<void*>(uintptr_t{1}), L"test.versioned", 1, 0,
        nullptr, 0, &result, sizeof(result), nullptr) == SUNWARD_NOT_READY);
    // A successful call after recursion/reentry proves callback scope restoration.
    check(call(L"test.versioned", 1, 0, &result) == SUNWARD_OK && result == 11);
    if (fault_requested) {
        check(call(L"test.fault", 1, 0) == SUNWARD_INTERNAL_ERROR);
        check(call(L"test.versioned", 1, 0, &result) == SUNWARD_NOT_READY);
        check(host.call_service(host.module_context, L"test.versioned", 1,
            nullptr, 0, &result, sizeof(result), nullptr) == SUNWARD_NOT_READY);
    }
#endif
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() {
    check(host.is_game_thread(host.module_context) == 1);
#ifndef SERVICE_PROVIDER
    int32_t result = 0;
    check(call(L"test.versioned", 1, 0, &result) == (fault_requested ? SUNWARD_NOT_READY : SUNWARD_OK));
    if (!fault_requested) check(result == 11);
    check(services.register_service(host.module_context, L"test.shutdown", {1, 0}, cycle, nullptr) == SUNWARD_NOT_READY);
#endif
}
