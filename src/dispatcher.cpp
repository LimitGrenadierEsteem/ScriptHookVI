#include "host_internal.h"
#include "runtime_extensions.h"
#include "status_overlay.h"
#include "gameplay_commands.h"
#include <algorithm>
#include <cmath>

using namespace sunward::host;

namespace {
int32_t validate_tick(double dt) noexcept {
    const auto thread = owner.load(std::memory_order_acquire);
    if (!thread) return SUNWARD_NOT_READY;
    if (thread != GetCurrentThreadId()) return SUNWARD_WRONG_THREAD;
    if (!std::isfinite(dt) || dt < 0.0) return SUNWARD_INVALID_ARGUMENT;
    return SUNWARD_OK;
}

void recover_overlay() {
    static bool warning = false;
    const bool available = sunward::status_overlay::ensure();
    if (available == !warning) return;
    warning = !available;
    sunward::log::message(available
        ? L"Script Hook VI status overlay restored"
        : L"Script Hook VI status overlay unavailable; retrying");
}

// Only a successfully dispatched frame emits FRAME_END. Every exit clears
// the owner-thread frame context, including C++ unwinding.
class FrameScope {
public:
    FrameScope(uint64_t frame, double dt) : frame_(frame), dt_(dt) {}
    FrameScope(const FrameScope&) = delete;
    FrameScope& operator=(const FrameScope&) = delete;
    ~FrameScope() { clear_frame_context(); }
    void begin() { begin_frame_context(frame_, dt_); }
    void finish() noexcept {
        end_frame_context();
        extensions::frame_end(frame_, dt_);
    }
private:
    uint64_t frame_;
    double dt_;
};

bool dispatch_module(Module& module, Registry& reg, double dt) {
    if (!module.tick) return false;
    const auto start = Clock::now();
    auto& record = reg.records[module.index];
    CallbackScope scope(&module);
    try {
        module.tick(dt);
    } catch (...) {
        module.tick = nullptr;
        record.state = SUNWARD_MODULE_TICK_DISABLED;
        callback_errors.fetch_add(1, std::memory_order_relaxed);
        sunward::log::record(record, L"tick disabled after C++ exception");
        remove_module_resources(&module);
    }
    const auto elapsed = elapsed_us(start);
    ++record.ticks;
    record.tick_total_us += elapsed;
    record.tick_max_us = std::max(record.tick_max_us, elapsed);
    return true;
}

uint64_t dispatch_modules(double dt) {
    auto& reg = registry();
    uint64_t dispatched = 0;
    for (auto* module : reg.ticking)
        if (dispatch_module(*module, reg, dt)) ++dispatched;
    return dispatched;
}

void retire_disabled_ticks() {
    auto& ticking = registry().ticking;
    // A task, event or service can disable a module before or after its
    // own tick. Compact once, after all frame-end callbacks.
    const auto end = std::remove_if(ticking.begin(), ticking.end(),
        [](Module* module) { return !module->tick; });
    if (end == ticking.end()) return;
    ticking.erase(end, ticking.end());
    tick_active.store(static_cast<uint32_t>(ticking.size()), std::memory_order_release);
}

void publish_completed_tick(Clock::time_point began, uint64_t dispatched) {
    callbacks.fetch_add(dispatched, std::memory_order_relaxed);
    retire_disabled_ticks();
    refresh_module_diagnostics();
    const auto elapsed = elapsed_us(began);
    tick_total_us.fetch_add(elapsed, std::memory_order_relaxed);
    max_value(tick_max_us, elapsed);
    last_tick_ms.store(GetTickCount64(), std::memory_order_release);
    if (completed_ticks.fetch_add(1, std::memory_order_acq_rel) == 0)
        sunward::log::message(L"Session health: first Hook Tick completed");
}
}

extern "C" int32_t __cdecl SunwardHookTick(double dt) {
    Gate gate;
    if (!gate.acquired) return SUNWARD_BUSY;
    const auto status = validate_tick(dt);
    if (status != SUNWARD_OK) return status;

    // The overlay is cosmetic: its recovery must not stop gameplay callbacks.
    try { recover_overlay(); } catch (...) {}
    try {
        const auto began = Clock::now();
        const auto frame = ticks.fetch_add(1, std::memory_order_relaxed) + 1;
        uint64_t dispatched = 0;
        {
            FrameScope context(frame, dt);
            context.begin();
            extensions::frame(frame, dt);
            extensions::dispatch_commands();
            dispatch_tasks(SUNWARD_TASKS_PER_FRAME);
            dispatched = dispatch_modules(dt);
            context.finish();
        }
        publish_completed_tick(began, dispatched);
        gameplay_commands::finish_frame(frame,true);
        return SUNWARD_OK;
    } catch (...) {
        gameplay_commands::reset();
        // Do not unwind a C++ exception through the exported C ABI.
        // FrameScope and Gate release the frame and admission state.
        try { sunward::log::message(L"Hook Tick aborted after internal C++ exception"); }
        catch (...) {}
        return SUNWARD_INTERNAL_ERROR;
    }
}
