#include <sunward/sdk/host.h>
#include <sunward/sdk/configuration.h>
#include <algorithm>
#include <iterator>

namespace {
namespace configuration = sunward::sdk::configuration;
sunward::sdk::Host host;
int module_anchor = 0; // Address belongs to this ASI, not the launcher or CWD.
bool initialized = false;
constexpr wchar_t default_greeting[] = L"Hello from Sunward SDK.";
wchar_t greeting[160]{};
constexpr char defaults[] =
    "; Created beside SunwardSDKExample.asi after successful initialization.\r\n"
    "; Existing files and user comments are never overwritten.\r\n"
    "[SDKExample]\r\n"
    "greeting=Hello from Sunward SDK.\r\n";

void __cdecl startup_task(void*) noexcept {
    // Tasks run on the game thread. Keep callbacks short; load configuration
    // once in Init, not on every frame or inside a scheduled task.
    if (initialized) (void)host.log(greeting);
}
}

extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi() noexcept {
    return SUNWARD_SCRIPT_ABI;
}

extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(
    const SunwardScriptHostV1* api) noexcept {
    if (initialized) return SUNWARD_BUSY;
    host = sunward::sdk::Host(api);
    const auto ready = host.status();
    if (ready != SUNWARD_OK) { host = sunward::sdk::Host{}; return ready; }
    try {
        std::fill(std::begin(greeting), std::end(greeting), L'\0');
        std::copy(std::begin(default_greeting), std::end(default_greeting), greeting);
        bool game_thread = false;
        const auto thread_status = host.is_game_thread(game_thread);
        if (thread_status != SUNWARD_UNSUPPORTED
            && (thread_status != SUNWARD_OK || !game_thread)) {
            host = sunward::sdk::Host{};
            return thread_status == SUNWARD_OK ? SUNWARD_WRONG_THREAD : thread_status;
        }
        const auto path = configuration::adjacent_path(&module_anchor, L"SunwardSDKExample.ini");
        wchar_t configured[std::size(greeting)]{};
        if (configuration::read_value(path, L"SDKExample", L"greeting",
                configured, std::size(configured))) {
            for (std::size_t i = 0; i < std::size(greeting); ++i) greeting[i] = configured[i];
        }
        const auto queued = host.enqueue_task(startup_task);
        if (queued != SUNWARD_OK && queued != SUNWARD_UNSUPPORTED) {
            host = sunward::sdk::Host{};
            return queued;
        }
        initialized = true;
        if (queued == SUNWARD_UNSUPPORTED) startup_task(nullptr); // Older ABI-1 host.
        // Initialization has succeeded. Creation is separate from loading and
        // optional: a read-only directory does not disable a working plugin.
        if (configuration::create_if_missing(path, defaults) == configuration::CreateResult::unavailable)
            (void)host.log(L"SDK example loaded; its configuration file could not be created");
        return SUNWARD_OK;
    } catch (...) {
        initialized = false;
        host = sunward::sdk::Host{};
        return SUNWARD_INTERNAL_ERROR;
    }
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double) noexcept {
    // Optional per-frame work belongs here. This example only schedules startup.
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() noexcept {
    initialized = false;
    host = sunward::sdk::Host{}; // Never retain/use the borrowed host after Shutdown.
}
