#include "sunward_monitor.h"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

static_assert(sizeof(SunwardMonitorSettingsV1) == 16);
static_assert(sizeof(SunwardMonitorApiV1) == 24);

namespace {
namespace fs = std::filesystem;
using Prepare = void (__cdecl*)(int32_t);
using Status = int32_t (__cdecl*)();
using Failure = uint32_t (__cdecl*)();
using Borrowed = SunwardMonitorSettingsV1* (__cdecl*)();
using Outside = int32_t (__cdecl*)(uint32_t);
Status reenter = nullptr;
Borrowed borrowed = nullptr;
uint32_t callback_calls = 0, callback_failures = 0, callback_depth = 0;
uint32_t seen_options = 0, enabled_calls = 0, disabled_calls = 0;
int32_t callback_result = SUNWARD_OK;
bool throw_callback = false;
DWORD callback_thread = 0;

void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template<class T> T symbol(HMODULE module, const char* name) {
    const auto result = reinterpret_cast<T>(GetProcAddress(module, name));
    check(result != nullptr, name);
    return result;
}
int32_t __cdecl control(uint32_t enabled) {
    if (enabled == 1) ++enabled_calls;
    else if (enabled == 0) ++disabled_calls;
    else return SUNWARD_INVALID_ARGUMENT;
    return SUNWARD_OK;
}
int32_t __cdecl configure(const SunwardMonitorSettingsV1* settings, uint32_t size) {
    ++callback_calls;
    // Bound a broken reentrancy guard so the probe reports failure instead of
    // recursively overflowing the process stack.
    if (callback_depth != 0) { ++callback_failures; return SUNWARD_INTERNAL_ERROR; }
    struct Depth { Depth() { ++callback_depth; } ~Depth() { --callback_depth; } } depth;
    auto* original = borrowed();
    if (!settings || size != sizeof(*settings) || !original || original == settings
        || GetCurrentThreadId() != callback_thread) {
        ++callback_failures;
        return SUNWARD_INTERNAL_ERROR;
    }
    const auto snapshot = *settings;
    if (snapshot.size != sizeof(snapshot) || snapshot.version != SUNWARD_MONITOR_SETTINGS_VERSION
        || snapshot.detail_level > SUNWARD_MONITOR_DETAILED || snapshot.dock_side > SUNWARD_MONITOR_RIGHT) {
        ++callback_failures;
        return SUNWARD_INTERNAL_ERROR;
    }
    seen_options |= 1u << (snapshot.detail_level * 2 + snapshot.dock_side);
    // Changing the caller's buffer synchronously cannot change the runtime's
    // view of the copied request. Restore it for the next fixture assertion.
    const auto previous = *original;
    original->detail_level = (previous.detail_level + 1) % 3;
    original->dock_side = previous.dock_side ^ 1u;
    if (settings->detail_level != snapshot.detail_level || settings->dock_side != snapshot.dock_side)
        ++callback_failures;
    *original = previous;
    if (reenter() != SUNWARD_BUSY) ++callback_failures;
    if (SunwardHookConfigureMonitorDisplay(nullptr) != SUNWARD_BUSY) ++callback_failures;
    if (SunwardHookShutdown() != SUNWARD_BUSY) ++callback_failures;
    if (throw_callback) throw std::runtime_error("intentional runtime callback exception");
    return callback_result;
}
struct Cleanup {
    fs::path root;
    HMODULE fixture = nullptr;
    bool running = false;
    bool owns_root = false;
    ~Cleanup() {
        if (running) SunwardHookShutdown();
        SunwardHookConfigureMonitorDisplay(nullptr);
        SunwardHookConfigureMonitor(nullptr);
        if (fixture) FreeLibrary(fixture);
        std::error_code ec;
        if (owns_root) fs::remove_all(root, ec);
    }
};
}

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 2, "expected monitor bridge fixture path");
        Cleanup cleanup;
        cleanup.root = fs::temp_directory_path() / (L"sunward-monitor-bridge-"
            + std::to_wstring(static_cast<unsigned long>(GetCurrentProcessId())));
        std::error_code ec;
        cleanup.owns_root = fs::create_directory(cleanup.root, ec);
        check(cleanup.owns_root && !ec, "create unique probe directory");
        fs::create_directory(cleanup.root / L"scripts");
        const auto installed = cleanup.root / L"scripts" / L"monitor_bridge_fixture.asi";
        fs::copy_file(fs::path(argv[1]), installed);
        cleanup.fixture = LoadLibraryExW(installed.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        check(cleanup.fixture != nullptr, "load fixture witness");
        const auto prepare = symbol<Prepare>(cleanup.fixture, "SunwardMonitorFixturePrepare");
        const auto failure = symbol<Failure>(cleanup.fixture, "SunwardMonitorFixtureFailure");
        const auto shutdown_status = symbol<Status>(cleanup.fixture, "SunwardMonitorFixtureShutdownStatus");
        const auto outside = symbol<Outside>(cleanup.fixture, "SunwardMonitorFixtureOutside");
        reenter = symbol<Status>(cleanup.fixture, "SunwardMonitorFixtureReenter");
        borrowed = symbol<Borrowed>(cleanup.fixture, "SunwardMonitorFixtureBorrowed");
        callback_thread = GetCurrentThreadId();
        check(SunwardHookAbi() == 1, "existing ABI remains 1");
        check(SunwardHookConfigureMonitor(control) == SUNWARD_OK, "register legacy callback");
        check(SunwardHookConfigureMonitorDisplay(nullptr) == SUNWARD_OK, "absent display callback is valid");

        auto round = [&](int32_t expected, bool callback_present) {
            callback_calls = callback_failures = seen_options = 0;
            const auto prior_enables = enabled_calls, prior_disables = disabled_calls;
            prepare(expected);
            check(SunwardHookInitialize(cleanup.root.c_str()) == SUNWARD_OK, "initialize host");
            cleanup.running = true;
            if (failure()) std::cerr << "Fixture assertion line " << failure() << '\n';
            check(failure() == 0 && SunwardHookLoadedCount() == 1, "fixture accepts real bridge contract");
            check(callback_calls == (callback_present ? 6u : 0u) && callback_failures == 0,
                "only valid settings reach copied, non-reentrant runtime callback");
            check(seen_options == (callback_present ? 0x3Fu : 0u), "all six detail/dock combinations");
            check(enabled_calls - prior_enables == (expected == SUNWARD_UNSUPPORTED ? 1u : 0u)
                && disabled_calls - prior_disables == (expected == SUNWARD_UNSUPPORTED ? 1u : 0u),
                "legacy bool fallback preserves enable/disable contract");
            check(outside(0) == SUNWARD_NOT_READY && outside(1) == SUNWARD_NOT_READY,
                "cached table cannot be used outside an active callback");
            int32_t worker_apply = SUNWARD_OK, worker_query = SUNWARD_OK;
            std::thread worker([&] { worker_apply = outside(0); worker_query = outside(1); });
            worker.join();
            check(worker_apply == SUNWARD_WRONG_THREAD && worker_query == SUNWARD_WRONG_THREAD,
                "cached table rejects worker thread");
            check(SunwardHookConfigureMonitorDisplay(nullptr) == SUNWARD_BUSY, "cannot unregister while active");
            check(SunwardHookConfigureMonitorDisplay(configure) == SUNWARD_BUSY, "cannot register while active");
            check(SunwardHookConfigureMonitor(nullptr) == SUNWARD_BUSY, "legacy registration gate unchanged");
            SunwardHookStatsV1 stats{};
            check(SunwardHookGetStats(&stats, sizeof(stats)) == SUNWARD_OK, "get callback diagnostics");
            check(stats.callback_errors == (throw_callback ? 6u : 0u), "runtime exception diagnostics");
            check(SunwardHookShutdown() == SUNWARD_OK, "shutdown host");
            cleanup.running = false;
            check(shutdown_status() == SUNWARD_NOT_READY, "revoked shutdown callback cannot configure monitor");
        };
        round(SUNWARD_UNSUPPORTED, false);
        check(SunwardHookConfigureMonitorDisplay(configure) == SUNWARD_OK, "register new callback after shutdown");
        round(SUNWARD_OK, true);
        round(SUNWARD_OK, true); // Registration persists across reinitialize.
        callback_result = SUNWARD_IO_ERROR;
        round(SUNWARD_IO_ERROR, true);
        throw_callback = true;
        round(SUNWARD_INTERNAL_ERROR, true);
        throw_callback = false;
        callback_result = SUNWARD_UNSUPPORTED;
        round(SUNWARD_UNSUPPORTED, true);
        check(SunwardHookConfigureMonitorDisplay(nullptr) == SUNWARD_OK, "clear callback after shutdown");
        round(SUNWARD_UNSUPPORTED, false);
        std::cout << "Monitor optional API: layout, validation, context/thread, copy, reentry, exceptions, fallback and restart PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Monitor bridge probe FAIL: " << error.what() << '\n';
        return 1;
    }
}
