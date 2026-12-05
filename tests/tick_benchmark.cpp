#include "sunward_script_hook.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr uint32_t warmup_frames = 100;
constexpr uint32_t measured_frames = 2000;
enum Counter : uint32_t { Ticks, Attempted, Accepted, Busy, Executed, Services, Errors, CounterCount };
using Counts = std::array<uint64_t, CounterCount>;
using ReadCounters = int32_t (__cdecl*)(uint64_t*, uint32_t);
using StopSubmissions = void (__cdecl*)();

#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL " #x "\n"; return false; } } while (0)

struct HookSession {
    bool active = false;
    ~HookSession() {
        if (active && SunwardHookShutdown() != SUNWARD_OK)
            std::cerr << "FAIL emergency hook shutdown\n";
    }
};

struct FixtureRef {
    HMODULE handle;
    ReadCounters read;
    StopSubmissions stop;
    FixtureRef(HMODULE h, ReadCounters r, StopSubmissions s) : handle(h), read(r), stop(s) {}
    FixtureRef(FixtureRef&& other) noexcept :
        handle(std::exchange(other.handle, nullptr)), read(other.read), stop(other.stop) {}
    FixtureRef(const FixtureRef&) = delete;
    FixtureRef& operator=(const FixtureRef&) = delete;
    ~FixtureRef() { if (handle) FreeLibrary(handle); }
};

static bool read_counters(const std::vector<FixtureRef>& fixtures, std::vector<Counts>& result) {
    CHECK(fixtures.size() == result.size());
    for (size_t i = 0; i < fixtures.size(); ++i)
        CHECK(fixtures[i].read(result[i].data(), CounterCount) == SUNWARD_OK);
    return true;
}

static Counts total_counters(const std::vector<Counts>& modules) {
    Counts total{};
    for (const auto& module : modules)
        for (size_t i = 0; i < CounterCount; ++i) total[i] += module[i];
    return total;
}

static uint64_t percentile(const std::vector<uint64_t>& sorted, size_t percent) {
    // Nearest rank: ceil(p * N / 100), using one-based ranks.
    return sorted[(percent * sorted.size() + 99) / 100 - 1];
}

static bool run_case(const fs::path& root, const fs::path& fixture, uint32_t modules, bool mixed) {
    const auto scripts = root / L"scripts";
    std::error_code ec;
    fs::create_directories(scripts, ec);
    CHECK(!ec);
    std::vector<fs::path> paths;
    paths.reserve(modules);
    for (uint32_t i = 0; i < modules; ++i) {
        paths.push_back(scripts / (L"bench-" + std::to_wstring(i) + L".asi"));
        CHECK(fs::copy_file(fixture, paths.back(), fs::copy_options::none, ec));
        CHECK(!ec);
    }

    // Only this test process observes the mode, and only fixture Init reads it.
    CHECK(SetEnvironmentVariableW(L"SUNWARD_TEST_BENCHMARK_MIXED", mixed ? L"1" : nullptr));
    struct ClearMode {
        ~ClearMode() { SetEnvironmentVariableW(L"SUNWARD_TEST_BENCHMARK_MIXED", nullptr); }
    } clear_mode;
    const auto init_began = Clock::now();
    const int32_t init_status = SunwardHookInitialize(root.c_str());
    const auto init_us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - init_began).count();
    CHECK(init_status == SUNWARD_OK);
    HookSession session;
    session.active = true;
    CHECK(SunwardHookLoadedCount() == modules);

    std::vector<FixtureRef> fixtures;
    fixtures.reserve(modules);
    for (const auto& path : paths) {
        const HMODULE module = LoadLibraryW(path.c_str());
        CHECK(module != nullptr);
        const auto read = reinterpret_cast<ReadCounters>(GetProcAddress(module, "SunwardBenchmarkReadCounters"));
        const auto stop = reinterpret_cast<StopSubmissions>(GetProcAddress(module, "SunwardBenchmarkStopSubmissions"));
        fixtures.emplace_back(module, read, stop);
        CHECK(read && stop);
    }

    for (uint32_t i = 0; i < warmup_frames; ++i)
        CHECK(SunwardHookTick(1.0 / 60.0) == SUNWARD_OK);

    SunwardHookStatsV2 before{};
    CHECK(SunwardHookGetStats(&before.v1, sizeof(before)) == SUNWARD_OK);
    std::vector<Counts> module_before(modules), module_after(modules), module_final(modules);
    CHECK(read_counters(fixtures, module_before));
    const Counts totals_before = total_counters(module_before);

    std::vector<uint64_t> samples;
    samples.reserve(measured_frames);
    uint64_t previous_executed = before.tasks_executed;
    uint64_t maximum_tasks_per_tick = 0;
    for (uint32_t i = 0; i < measured_frames; ++i) {
        const auto began = Clock::now();
        const int32_t status = SunwardHookTick(1.0 / 60.0);
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - began).count();
        CHECK(status == SUNWARD_OK);
        samples.push_back(static_cast<uint64_t>(elapsed));
        if (mixed) {
            // Validate the drain bound outside the measured interval.
            SunwardHookStatsV2 current{};
            CHECK(SunwardHookGetStats(&current.v1, sizeof(current)) == SUNWARD_OK);
            CHECK(current.tasks_executed >= previous_executed);
            const uint64_t completed = current.tasks_executed - previous_executed;
            CHECK(completed <= SUNWARD_TASKS_PER_FRAME);
            maximum_tasks_per_tick = std::max(maximum_tasks_per_tick, completed);
            previous_executed = current.tasks_executed;
        }
    }

    SunwardHookStatsV2 after{};
    CHECK(SunwardHookGetStats(&after.v1, sizeof(after)) == SUNWARD_OK);
    CHECK(after.v1.ticks == warmup_frames + measured_frames);
    CHECK(after.v1.callbacks == static_cast<uint64_t>(modules) * after.v1.ticks);
    CHECK(after.v1.discovered == modules && after.v1.loaded == modules && after.v1.tick_active == modules);
    CHECK(after.v1.rejected == 0 && after.v1.quarantined == 0 && after.v1.callback_errors == 0);
    CHECK(after.task_errors == 0);
    CHECK(read_counters(fixtures, module_after));
    const Counts totals_after = total_counters(module_after);
    CHECK(totals_after[Ticks] == after.v1.callbacks && totals_after[Errors] == 0);
    CHECK(totals_after[Attempted] == totals_after[Accepted] + totals_after[Busy]);
    CHECK(totals_after[Accepted] == after.tasks_queued && totals_after[Executed] == after.tasks_executed);
    CHECK(totals_after[Services] == after.services_called);
    CHECK(after.tasks_queued >= after.tasks_executed);
    const uint64_t pending = after.tasks_queued - after.tasks_executed;
    CHECK(pending <= SUNWARD_TASK_QUEUE_CAPACITY);

    const uint64_t requested = totals_after[Attempted] - totals_before[Attempted];
    const uint64_t accepted = totals_after[Accepted] - totals_before[Accepted];
    const uint64_t rejected_busy = totals_after[Busy] - totals_before[Busy];
    const uint64_t executed = totals_after[Executed] - totals_before[Executed];
    const uint64_t services = totals_after[Services] - totals_before[Services];
    CHECK(requested == accepted + rejected_busy);
    if (mixed) {
        CHECK(requested == static_cast<uint64_t>(modules) * measured_frames);
        CHECK(services == static_cast<uint64_t>(modules) * measured_frames);
        if (modules <= SUNWARD_TASKS_PER_FRAME) CHECK(rejected_busy == 0);
        else CHECK(rejected_busy > 0);
    } else {
        CHECK(requested == 0 && executed == 0 && services == 0 && pending == 0);
    }

    uint64_t minimum_module_tasks = UINT64_MAX;
    uint64_t maximum_module_tasks = 0;
    for (uint32_t i = 0; i < modules; ++i) {
        const uint64_t completed = module_after[i][Executed] - module_before[i][Executed];
        minimum_module_tasks = std::min(minimum_module_tasks, completed);
        maximum_module_tasks = std::max(maximum_module_tasks, completed);
        CHECK(module_after[i][Ticks] == warmup_frames + measured_frames);
        CHECK(module_after[i][Errors] == 0);
        fixtures[i].stop();
    }
    // Under this equal-priority workload, every ASI must make measured progress.
    if (mixed) CHECK(minimum_module_tasks > 0);

    const uint64_t drain_frames = (pending + SUNWARD_TASKS_PER_FRAME - 1) / SUNWARD_TASKS_PER_FRAME;
    CHECK(drain_frames <= (SUNWARD_TASK_QUEUE_CAPACITY + SUNWARD_TASKS_PER_FRAME - 1) / SUNWARD_TASKS_PER_FRAME);
    for (uint64_t i = 0; i < drain_frames; ++i)
        CHECK(SunwardHookTick(1.0 / 60.0) == SUNWARD_OK);
    SunwardHookStatsV2 final_stats{};
    CHECK(SunwardHookGetStats(&final_stats.v1, sizeof(final_stats)) == SUNWARD_OK);
    CHECK(final_stats.tasks_queued == after.tasks_queued);
    CHECK(final_stats.tasks_executed == final_stats.tasks_queued);
    CHECK(final_stats.v1.callback_errors == 0 && final_stats.task_errors == 0);
    CHECK(final_stats.v1.callbacks == static_cast<uint64_t>(modules) * final_stats.v1.ticks);
    CHECK(final_stats.v1.ticks == warmup_frames + measured_frames + drain_frames);
    CHECK(read_counters(fixtures, module_final));
    for (const auto& module : module_final) {
        CHECK(module[Accepted] == module[Executed]);
        CHECK(module[Errors] == 0);
        CHECK(module[Ticks] == final_stats.v1.ticks);
        CHECK(module[Services] == (mixed ? final_stats.v1.ticks : 0));
    }

    // Drop inspection references before shutdown so the host performs the final unload.
    fixtures.clear();
    const auto shutdown_began = Clock::now();
    const int32_t shutdown_status = SunwardHookShutdown();
    const auto shutdown_us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - shutdown_began).count();
    session.active = false;
    CHECK(shutdown_status == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 0);

    const uint64_t total_ns = std::accumulate(samples.begin(), samples.end(), uint64_t{0});
    std::sort(samples.begin(), samples.end());
    std::cout << "scenario=" << (mixed ? "tasks_services" : "dispatch")
              << " modules=" << modules
              << " p50_ns=" << percentile(samples, 50)
              << " p95_ns=" << percentile(samples, 95)
              << " p99_ns=" << percentile(samples, 99)
              << " max_ns=" << samples.back()
              << " mean_ns=" << static_cast<double>(total_ns) / measured_frames
              << " init_us=" << init_us << " shutdown_us=" << shutdown_us
              << " measured_callbacks=" << static_cast<uint64_t>(modules) * measured_frames
              << " requested_tasks=" << requested << " accepted_tasks=" << accepted
              << " busy_tasks=" << rejected_busy << " executed_tasks=" << executed
              << " services=" << services
              << " queued_at_start=" << before.tasks_queued - before.tasks_executed
              << " queued_at_end=" << pending
              << " max_tasks_per_tick=" << maximum_tasks_per_tick
              << " min_module_executed=" << minimum_module_tasks
              << " max_module_executed=" << maximum_module_tasks
              << " drain_frames=" << drain_frames
              << " callback_errors=" << final_stats.v1.callback_errors
              << " task_errors=" << final_stats.task_errors << "\n";
    return true;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2 || argc > 3) {
        std::cerr << "usage: tick_benchmark <fixture.asi> [all|baseline|mixed]\n";
        return 2;
    }
    const std::wstring mode = argc == 3 ? argv[2] : L"all";
    if (mode != L"all" && mode != L"baseline" && mode != L"mixed") return 2;
    try {
        const auto root = fs::temp_directory_path() /
            (L"sunward-tick-benchmark-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(root, ec);
        if (ec) return 3;
        fs::create_directories(root, ec);
        if (ec) return 4;
        struct Cleanup {
            fs::path path;
            ~Cleanup() { std::error_code error; fs::remove_all(path, error); }
        } cleanup{root};
        const fs::path fixture = fs::absolute(fs::path(argv[1]), ec);
        if (ec) return 4;

        std::cout << "benchmark=synthetic_asi hook_abi=" << SunwardHookAbi()
                  << " hook_version=0x" << std::hex << SunwardHookVersion() << std::dec
                  << " pointer_bits=" << sizeof(void*) * 8
                  << " warmup_frames=" << warmup_frames << " measured_frames=" << measured_frames
                  << " queue_capacity=" << SUNWARD_TASK_QUEUE_CAPACITY
                  << " tasks_per_frame=" << SUNWARD_TASKS_PER_FRAME
                  << " clock=steady_clock quantiles=nearest_rank\n";
        for (bool mixed : {false, true}) {
            if ((mode == L"baseline" && mixed) || (mode == L"mixed" && !mixed)) continue;
            for (const uint32_t modules : {1u, 10u, 50u, 100u}) {
                const auto case_root = root / ((mixed ? L"mixed-" : L"dispatch-") + std::to_wstring(modules));
                if (!run_case(case_root, fixture, modules, mixed)) return 5;
            }
        }
        std::cout << "Synthetic ASI dispatch/tasks/services benchmark PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL benchmark exception: " << error.what() << "\n";
        return 6;
    }
}
