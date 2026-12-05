#pragma once
#include <sunward/sdk/host.h>

namespace sunward::sdk {
// Owns a plugin object and a borrowed Host view for one Init/Shutdown cycle.
// Only call these methods on the Hook owner thread. The object constructor
// must be inert; allocate/start resources in init(), not during DLL loading.
// init(Host) returns SunwardStatus. On a failure return, the plugin must have
// released its partially-created resources; the host cancels queued work.
// shutdown(Host) must stop/join workers. Exceptions intentionally propagate
// to the host's quarantine policy, rather than disguising failed callbacks.
template<class Plugin, uint64_t RequiredCapabilities = 0>
class PluginLifecycle final {
public:
    PluginLifecycle() = default;
    PluginLifecycle(const PluginLifecycle&) = delete;
    PluginLifecycle& operator=(const PluginLifecycle&) = delete;

    int32_t initialize(const SunwardScriptHostV1* api) {
        if (phase_ != Phase::idle) return SUNWARD_BUSY;
        Host candidate(api);
        const auto ready = candidate.status();
        if (ready != SUNWARD_OK) return ready;
        if (!candidate.supports(RequiredCapabilities)) return SUNWARD_UNSUPPORTED;
        host_ = candidate;
        phase_ = Phase::initializing;
        try {
            const auto result = plugin_.init(host_);
            if (result != SUNWARD_OK) { reset(); return result; }
            phase_ = Phase::active;
            return SUNWARD_OK;
        } catch (...) { reset(); throw; }
    }

    void tick(double seconds) {
        if (phase_ == Phase::active) plugin_.tick(host_, seconds);
    }

    void shutdown() {
        if (phase_ != Phase::active) return;
        phase_ = Phase::stopping;
        try { plugin_.shutdown(host_); }
        catch (...) { reset(); throw; }
        reset();
    }

    bool active() const noexcept { return phase_ == Phase::active; }

private:
    enum class Phase { idle, initializing, active, stopping };
    Phase phase_ = Phase::idle;
    Host host_{};
    Plugin plugin_{};
    void reset() noexcept { host_ = Host{}; phase_ = Phase::idle; }
};
} // namespace sunward::sdk

// Use exactly one macro, once in a .cpp file, outside other namespaces.
// The no-Tick form does not export a dummy frame callback.
#define SUNWARD_SDK_PLUGIN(Type, RequiredCapabilities)                         \
    namespace { ::sunward::sdk::PluginLifecycle<Type, (RequiredCapabilities)> sunward_plugin; } \
    extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() noexcept { return SUNWARD_SCRIPT_ABI; } \
    extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* api) { return sunward_plugin.initialize(api); } \
    extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() { sunward_plugin.shutdown(); }

#define SUNWARD_SDK_TICK_PLUGIN(Type, RequiredCapabilities)                    \
    SUNWARD_SDK_PLUGIN(Type, RequiredCapabilities)                             \
    extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double seconds) { sunward_plugin.tick(seconds); }
