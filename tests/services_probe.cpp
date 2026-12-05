#include "sunward_extensions.h"
#include <windows.h>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

namespace fs = std::filesystem;
static_assert(sizeof(SunwardHookStatsV1) == 72);
static_assert(sizeof(SunwardModuleInfoV1) == 568);
static_assert(offsetof(SunwardScriptHostV1, query_api) == 88);
static_assert(sizeof(SunwardApiHeaderV1) == 16);
static_assert(sizeof(SunwardServicesApiV1) == 32);
#define CHECK(condition) do { if (!(condition)) { std::cerr << "FAIL " #condition " at " << __LINE__ << '\n'; return false; } } while (0)
using Failures = uint32_t (__cdecl*)();
using Outside = int32_t (__cdecl*)();
using ArmFault = void (__cdecl*)();
struct Session {
    fs::path root;
    HMODULE provider = nullptr, consumer = nullptr;
    bool initialized = false;
    ~Session() {
        if (initialized) SunwardHookShutdown();
        if (consumer) FreeLibrary(consumer);
        if (provider) FreeLibrary(provider);
        std::error_code ec; fs::remove_all(root, ec);
    }
};
bool run_case(const fs::path& provider, const fs::path& consumer, bool fault) {
    Session session;
    session.root = fs::temp_directory_path() / (L"sunward-services-" +
        std::to_wstring(GetCurrentProcessId()) + (fault ? L"-fault" : L"-normal"));
    std::error_code ec; fs::remove_all(session.root, ec); CHECK(!ec);
    const auto scripts = session.root / L"scripts";
    fs::create_directories(scripts);
    const auto provider_path = scripts / L"z-provider.asi";
    const auto consumer_path = scripts / L"a-consumer.asi";
    fs::copy_file(provider, provider_path); fs::copy_file(consumer, consumer_path);
    std::ofstream(provider_path.string() + ".json") << R"({"schema":1,"id":"service.provider","version":"1.0.0"})";
    std::ofstream(consumer_path.string() + ".json") << R"({"schema":1,"id":"service.consumer","version":"1.0.0","depends":["service.provider"]})";
    CHECK(SunwardHookInitialize(session.root.c_str()) == SUNWARD_OK);
    session.initialized = true;
    CHECK(SunwardHookLoadedCount() == 2);
    session.provider = LoadLibraryW(provider_path.c_str());
    session.consumer = LoadLibraryW(consumer_path.c_str());
    CHECK(session.provider && session.consumer);
    const auto provider_failures = reinterpret_cast<Failures>(GetProcAddress(session.provider, "SunwardServiceFixtureFailures"));
    const auto consumer_failures = reinterpret_cast<Failures>(GetProcAddress(session.consumer, "SunwardServiceFixtureFailures"));
    const auto outside = reinterpret_cast<Outside>(GetProcAddress(session.consumer, "SunwardServiceFixtureOutside"));
    const auto arm = reinterpret_cast<ArmFault>(GetProcAddress(session.consumer, "SunwardServiceFixtureArmFault"));
    CHECK(provider_failures && consumer_failures && outside && arm);
    CHECK(outside() == SUNWARD_NOT_READY);
    int32_t worker_status = SUNWARD_OK;
    std::thread worker([&] { worker_status = outside(); }); worker.join();
    CHECK(worker_status == SUNWARD_WRONG_THREAD);
    if (fault) arm();
    CHECK(SunwardHookTick(1.0 / 60.0) == SUNWARD_OK);
    CHECK(provider_failures() == 0 && consumer_failures() == 0);
    SunwardHookStatsV2 stats{};
    CHECK(SunwardHookGetStats(&stats.v1, sizeof(stats)) == SUNWARD_OK);
    CHECK(stats.v1.callback_errors == (fault ? 1u : 0u));
    CHECK(stats.v1.quarantined == 0 && stats.v1.loaded == 2);
    CHECK(stats.v1.tick_active == (fault ? 1u : 2u));
    CHECK(SunwardHookTick(1.0 / 60.0) == SUNWARD_OK);
    CHECK(SunwardHookGetStats(&stats.v1, sizeof(stats)) == SUNWARD_OK);
    CHECK(stats.v1.tick_active == (fault ? 1u : 2u));
    struct LegacyStats { SunwardHookStatsV1 stats; uint64_t guard; } legacy{};
    legacy.guard = 0xABCD12345678EF00ull;
    CHECK(SunwardHookGetStats(&legacy.stats, sizeof(legacy.stats)) == SUNWARD_OK);
    CHECK(legacy.guard == 0xABCD12345678EF00ull && legacy.stats.size == sizeof(legacy.stats));
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    session.initialized = false;
    CHECK(provider_failures() == 0 && consumer_failures() == 0);
    CHECK(outside() == SUNWARD_WRONG_THREAD); // owner no longer exists; stale context is not dereferenced
    return true;
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    try {
        if (!run_case(argv[1], argv[2], false) || !run_case(argv[1], argv[2], true)) return 1;
        std::cout << "Versioned cross-module services, callback scope, recursion, teardown and ABI prefix PASS\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
