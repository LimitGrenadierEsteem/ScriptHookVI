#include "sunward_script_hook.h"
#include <windows.h>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <system_error>

namespace fs = std::filesystem;
// Keep these test-only indices in sync with init_fault_fixture.cpp.
enum Counter : uint32_t { InitCalls, ShutdownCalls, TickCalls, TaskCalls, ServiceCalls, Errors, CounterCount };
using ReadCounter = uint64_t (__cdecl*)(uint32_t);

#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL " #x "\n"; return 1; } } while (0)

struct HookSession {
    bool active = false;
    ~HookSession() {
        if (active && SunwardHookShutdown() != SUNWARD_OK)
            std::cerr << "FAIL emergency hook shutdown\n";
    }
};

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        std::cerr << "usage: init_fault_probe <fixture.asi>\n";
        return 2;
    }
    try {
        const auto root = fs::temp_directory_path() /
            (L"sunward-init-fault-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(root, ec);
        CHECK(!ec);
        fs::create_directories(root / L"scripts", ec);
        CHECK(!ec);
        struct Cleanup {
            fs::path path;
            ~Cleanup() { std::error_code error; fs::remove_all(path, error); }
        } cleanup{root};
        const auto installed = root / L"scripts" / L"init_fault.asi";
        CHECK(fs::copy_file(fs::path(argv[1]), installed, fs::copy_options::none, ec));
        CHECK(!ec);

        // Retain a reference before Init, since the host must reject and release
        // the failed module before Initialize returns. This preserves its counters.
        struct FixtureRef {
            HMODULE handle;
            ~FixtureRef() { if (handle) FreeLibrary(handle); }
        } fixture{LoadLibraryExW(installed.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)};
        CHECK(fixture.handle != nullptr);
        const auto read = reinterpret_cast<ReadCounter>(GetProcAddress(fixture.handle, "SunwardInitFaultReadCounter"));
        CHECK(read != nullptr);
        for (uint32_t i = 0; i < CounterCount; ++i) CHECK(read(i) == 0);

        HookSession session;
        CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
        session.active = true;
        CHECK(SunwardHookLoadedCount() == 0);
        CHECK(read(InitCalls) == 1 && read(ShutdownCalls) == 1);
        CHECK(read(ServiceCalls) == 1 && read(TickCalls) == 0 && read(TaskCalls) == 0);
        CHECK(read(Errors) == 0);

        SunwardModuleInfoV2 module{};
        CHECK(SunwardHookGetModuleInfo(0, &module.v1, sizeof(module)) == SUNWARD_OK);
        CHECK(module.v1.state == SUNWARD_MODULE_INIT_FAILED);
        CHECK(module.v1.init_status == SUNWARD_INTERNAL_ERROR);
        CHECK(module.v1.ticks == 0 && module.task_calls == 0 && module.service_calls == 1);
        SunwardHookStatsV2 stats{};
        CHECK(SunwardHookGetStats(&stats.v1, sizeof(stats)) == SUNWARD_OK);
        CHECK(stats.v1.discovered == 1 && stats.v1.loaded == 0 && stats.v1.rejected == 1);
        CHECK(stats.v1.tick_active == 0 && stats.v1.quarantined == 0);
        CHECK(stats.v1.callback_errors == 1 && stats.task_errors == 0);
        CHECK(stats.tasks_queued == 1 && stats.tasks_executed == 0 && stats.services_called == 1);

        for (uint32_t i = 0; i < 3; ++i) CHECK(SunwardHookTick(1.0 / 60.0) == SUNWARD_OK);
        CHECK(SunwardHookGetStats(&stats.v1, sizeof(stats)) == SUNWARD_OK);
        CHECK(stats.v1.ticks == 3 && stats.v1.callbacks == 0 && stats.v1.tick_active == 0);
        CHECK(stats.tasks_queued == 1 && stats.tasks_executed == 0);
        CHECK(stats.v1.callback_errors == 1 && stats.task_errors == 0);
        CHECK(read(TickCalls) == 0 && read(TaskCalls) == 0 && read(Errors) == 0);

        const int32_t shutdown_status = SunwardHookShutdown();
        session.active = false;
        CHECK(shutdown_status == SUNWARD_OK);
        CHECK(SunwardHookLoadedCount() == 0);
        CHECK(read(ShutdownCalls) == 1 && read(InitCalls) == 1);
        CHECK(read(TickCalls) == 0 && read(TaskCalls) == 0 && read(ServiceCalls) == 1 && read(Errors) == 0);
        std::cout << "Init self-service fault: rejection, one shutdown, owner thread and task cancellation PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL init fault probe exception: " << error.what() << "\n";
        return 3;
    }
}
