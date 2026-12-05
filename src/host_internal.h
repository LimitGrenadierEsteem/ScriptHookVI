#pragma once
#include "sunward_script_hook.h"
#include "sunward_extensions.h"
#include "sunward_monitor.h"
#include "logger.h"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <array>
#include <mutex>
#include <string>
#include <vector>
namespace sunward::host {
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
using Counter=std::atomic<uint64_t>;
enum class ModulePhase { Initializing, Active, Stopping, Stopped };
struct Module {
    static constexpr uint64_t magic_value = 0x53554E5741524434ull;
    uint64_t magic = magic_value;
    std::atomic<bool> active{true};
    ModulePhase phase = ModulePhase::Initializing; // owner thread only
    size_t pending_tasks = 0; // registry.task_mutex protects this counter
    HMODULE handle = nullptr;
    SunwardScriptTickFn tick = nullptr;
    SunwardScriptShutdownFn shutdown = nullptr;
    size_t index = 0;
    SunwardScriptHostV1 host_api{};
    ~Module() { magic = 0; if (handle) FreeLibrary(handle); }
};
struct Task {
    Module* module = nullptr;
    SunwardTaskFn callback = nullptr;
    void* context = nullptr;
    uint32_t priority = 0;
    uint64_t sequence = 0;
    uint64_t enqueued_frame = 0;
};
struct ModuleMetrics {
    uint64_t task_calls = 0, task_total_us = 0, task_max_us = 0, service_calls = 0;
};
struct Service {
    std::wstring name;
    uint32_t version = 0;
    Module* provider = nullptr;
    SunwardServiceFn callback = nullptr;
    void* context = nullptr;
    uint32_t major = 0, minor = 0; // major 0 denotes the legacy namespace
};
struct Registry {
    std::vector<std::unique_ptr<Module>> modules;
    std::vector<Module*> ticking;
    std::vector<SunwardModuleInfoV1> records;
    std::vector<ModuleMetrics> module_metrics;
    std::vector<Service> services;
    std::mutex service_mutex;
    std::array<Task, SUNWARD_TASK_QUEUE_CAPACITY> tasks{};
    size_t task_count = 0;
    size_t pending_modules = 0;
    uint64_t next_task_sequence = 1;
    std::mutex task_mutex;
};

Registry& registry();
extern std::atomic<DWORD> owner;
extern std::atomic<bool> busy;
// Runtime registration survives shutdown/reinitialize, like monitor_control.
extern std::atomic<SunwardMonitorConfigureFn> monitor_configure;
extern std::atomic<uint32_t> count, discovered, rejected, tick_active, quarantined;
extern Counter ticks, callbacks, callback_errors, tick_total_us, tick_max_us;
extern Counter tasks_queued, tasks_executed, task_errors, services_called;
extern Counter session_started_ms, completed_ticks, last_tick_ms;
void input_health(SunwardHookStatsV3& stats, SunwardInputHealthV1* detail=nullptr);
void begin_frame_context(uint64_t frame,double dt);
void end_frame_context() noexcept;
void clear_frame_context() noexcept;
const SunwardFrameContextV1& current_frame_context() noexcept;
extern thread_local Module* current_module;
struct CallbackScope {
    Module* previous;
    explicit CallbackScope(Module* module) : previous(current_module) { current_module = module; }
    ~CallbackScope() { current_module = previous; }
    CallbackScope(const CallbackScope&) = delete;
    CallbackScope& operator=(const CallbackScope&) = delete;
};
int32_t __cdecl is_game_thread(void* context);
int32_t __cdecl enqueue_task(void* context, SunwardTaskFn callback, void* callback_context, uint32_t priority);
int32_t __cdecl register_service(void* context, const wchar_t* name, uint32_t version, SunwardServiceFn callback, void* service_context);
int32_t __cdecl call_service(void* context, const wchar_t* name, uint32_t min_version, const void* request, uint32_t request_size, void* response, uint32_t response_size, uint32_t* actual_version);
int32_t __cdecl get_input_snapshot(void* context, SunwardInputSnapshotV1* out, uint32_t out_size);
int32_t __cdecl query_api(void* context, const wchar_t* name, uint32_t major,
    uint32_t minimum_minor, void* out, uint32_t out_size);
void reset_input_snapshot();
void dispatch_tasks(uint32_t limit);
void remove_module_resources(Module* module);
extern SunwardScriptHostV1 api;
struct Gate {
    bool acquired = !busy.exchange(true,std::memory_order_acq_rel);
    ~Gate(){if(acquired)busy.store(false,std::memory_order_release);}
};

inline uint64_t elapsed_us(Clock::time_point start) {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-start).count());
}
inline void max_value(Counter& counter, uint64_t value) {
    auto old=counter.load(std::memory_order_relaxed);
    while(old<value && !counter.compare_exchange_weak(old,value,std::memory_order_relaxed)) {}
}

bool ordinary_path(const fs::path& path,bool directory);
void reset_stats();
void refresh_module_diagnostics(bool force=false) noexcept;
void clear_module_diagnostics() noexcept;
void load_script(const fs::path& path,size_t index);
void clear_modules();
}
