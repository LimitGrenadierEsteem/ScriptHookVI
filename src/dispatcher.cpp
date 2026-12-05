#include "host_internal.h"
#include "runtime_extensions.h"
#include "status_overlay.h"
#include <algorithm>
#include <cmath>

using namespace sunward::host;

extern "C" int32_t __cdecl SunwardHookTick(double dt) {
    Gate gate;
    if (!gate.acquired) return SUNWARD_BUSY;
    const auto thread = owner.load(std::memory_order_acquire);
    if (!thread) return SUNWARD_NOT_READY;
    if (thread != GetCurrentThreadId()) return SUNWARD_WRONG_THREAD;
    if (!std::isfinite(dt) || dt < 0.0) return SUNWARD_INVALID_ARGUMENT;

    // Recover the cosmetic status overlay if its worker/window was lost.
    static bool overlay_warning = false;
    if (!sunward::status_overlay::ensure()) {
        if (!overlay_warning) {
            sunward::log::message(L"Script Hook VI status overlay unavailable; retrying");
            overlay_warning = true;
        }
    } else if (overlay_warning) {
        sunward::log::message(L"Script Hook VI status overlay restored");
        overlay_warning = false;
    }

    auto began = Clock::now();
    const auto frame=ticks.fetch_add(1,std::memory_order_relaxed)+1;
    begin_frame_context(frame,dt);
    extensions::frame(frame,dt);
    extensions::dispatch_commands();
    dispatch_tasks(SUNWARD_TASKS_PER_FRAME);

    auto& reg = registry();
    bool compact = std::any_of(reg.ticking.begin(), reg.ticking.end(),
        [](Module* module) { return !module->tick; });
    uint64_t dispatched = 0;

    for (auto* module : reg.ticking) {
        if (!module->tick) { compact = true; continue; }
        auto start = Clock::now();
        auto& record = reg.records[module->index];
        CallbackScope scope(module);
        try {
            module->tick(dt);
        } catch (...) {
            module->tick = nullptr;
            record.state = SUNWARD_MODULE_TICK_DISABLED;
            compact = true;
            callback_errors.fetch_add(1, std::memory_order_relaxed);
            sunward::log::record(record, L"tick disabled after C++ exception");
            remove_module_resources(module);
        }
        const auto elapsed = elapsed_us(start);
        ++record.ticks;
        record.tick_total_us += elapsed;
        record.tick_max_us = std::max(record.tick_max_us, elapsed);
        ++dispatched;
    }

    end_frame_context();
    extensions::frame_end(frame,dt);
    clear_frame_context();
    callbacks.fetch_add(dispatched, std::memory_order_relaxed);
    if (compact || std::any_of(reg.ticking.begin(), reg.ticking.end(),
        [](Module* module) { return !module->tick; })) {
        reg.ticking.erase(std::remove_if(reg.ticking.begin(), reg.ticking.end(),
            [](Module* module) { return !module->tick; }), reg.ticking.end());
        tick_active.store(static_cast<uint32_t>(reg.ticking.size()), std::memory_order_release);
    }
    refresh_module_diagnostics();
    const auto elapsed = elapsed_us(began);
    tick_total_us.fetch_add(elapsed, std::memory_order_relaxed);
    max_value(tick_max_us, elapsed);
    last_tick_ms.store(GetTickCount64(),std::memory_order_release);
    if(completed_ticks.fetch_add(1,std::memory_order_acq_rel)==0)
        sunward::log::message(L"Session health: first Hook Tick completed");
    return SUNWARD_OK;
}
