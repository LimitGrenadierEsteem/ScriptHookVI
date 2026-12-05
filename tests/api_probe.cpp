#include "sunward_script_hook.h"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>
namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL " #x "\\n"; return 1; } } while (0)
int wmain(int argc, wchar_t** argv) {
    CHECK(argc == 2);
    const auto root = fs::temp_directory_path() / (L"sunward-api-probe-" + std::to_wstring(static_cast<unsigned long>(GetCurrentProcessId())));
    std::error_code ec;
    fs::remove_all(root, ec); CHECK(!ec);
    fs::create_directories(root / L"scripts", ec); CHECK(!ec);
    const auto installed = root / L"scripts" / L"api_fixture.asi";
    fs::copy_file(fs::path(argv[1]), installed);
    struct Cleanup { fs::path path; ~Cleanup(){ std::error_code e; fs::remove_all(path,e); } } cleanup{root};
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 1);
    HMODULE fixture = LoadLibraryW(installed.c_str());
    CHECK(fixture != nullptr);
    using Order = uint32_t (__cdecl*)(uint32_t);
    auto order = reinterpret_cast<Order>(GetProcAddress(fixture, "SunwardApiFixtureOrder"));
    CHECK(order != nullptr);
    struct FutureInput { SunwardInputSnapshotV1 v1{}; uint64_t extension[4]{}; } published;
    auto& input=published.v1;
    input.size = sizeof(published);
    input.version = 1;
    input.available = 1;
    input.connected_pads = 1;
    input.key_count = 1;
    input.pads[0].buttons = 0x55;
    input.keys[0].virtual_key = 0x41;
    CHECK(SunwardHookPublishInput(&input) == SUNWARD_OK);
    CHECK(input.size == sizeof(published)); // Publisher-owned data is untouched.
    auto invalid=input;
    invalid.version=2;
    CHECK(SunwardHookPublishInput(&invalid) == SUNWARD_INVALID_ARGUMENT);
    invalid=input; invalid.key_count=65;
    CHECK(SunwardHookPublishInput(&invalid) == SUNWARD_INVALID_ARGUMENT);
    invalid=input; invalid.connected_pads=5;
    CHECK(SunwardHookPublishInput(&invalid) == SUNWARD_INVALID_ARGUMENT);
    invalid=input; invalid.size=sizeof(SunwardInputSnapshotV1)-1;
    CHECK(SunwardHookPublishInput(&invalid) == SUNWARD_INVALID_ARGUMENT);
    for (uint32_t i=0;i<8;++i) CHECK(SunwardHookTick(1.0/60.0) == SUNWARD_OK);
    SunwardHookStatsV2 stats{};
    CHECK(SunwardHookGetStats(&stats.v1,sizeof(stats)) == SUNWARD_OK);
    CHECK(stats.v1.ticks == 8);
    CHECK(stats.v1.callbacks == 8);
    CHECK(stats.tasks_queued == SUNWARD_TASK_QUEUE_CAPACITY);
    CHECK(stats.tasks_executed == SUNWARD_TASK_QUEUE_CAPACITY);
    CHECK(stats.task_errors == 0);
    CHECK(stats.services_called == 8);
    CHECK(order(0) == 3 && order(1) == 2 && order(2) == 1 && order(3) == 0);
    SunwardModuleInfoV2 module{};
    CHECK(SunwardHookGetModuleInfo(0,&module.v1,sizeof(module)) == SUNWARD_OK);
    CHECK(module.v1.state == SUNWARD_MODULE_ACTIVE);
    CHECK(module.v1.ticks == 8);
    CHECK(module.task_calls == SUNWARD_TASK_QUEUE_CAPACITY);
    CHECK(module.service_calls == 8);
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    FreeLibrary(fixture);
    std::cout << "GameThread, worker enqueue, bounded priority scheduler, service registry and profiler PASS\\n";
    return 0;
}
