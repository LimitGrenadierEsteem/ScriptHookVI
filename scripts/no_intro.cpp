#include <sunward/sdk/cdk.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>

// NoIntro is loaded early by the runtime, before ordinary ASI initialization.
// Preserve both early native exports; only the implementation uses the CDK.
namespace {
struct Signature {
    std::uint32_t width = 0, height = 0, frames = 0, rate = 0, divisor = 0;
    bool armed = false;
    bool consumed = false;
};
std::mutex signature_mutex;
Signature signature;
int module_anchor = 0;

constexpr char defaults[] =
    "; Sunward NoIntro configuration. Created beside the ASI after successful Init.\r\n"
    "; Existing INI files and comments are never overwritten.\r\n"
    "; An intro is skipped only on an EXACT match, and only once per Configure.\r\n"
    "[Intro]\r\n"
    "; 1 allows exact matching; zeroed dimensions keep the safe observation-only mode.\r\n"
    "Enabled=1\r\n"
    "Width=0\r\n"
    "Height=0\r\n"
    "Frames=0\r\n"
    "FrameRate=0\r\n"
    "FrameRateDiv=0\r\n";

namespace configuration = sunward::sdk::configuration;
} // namespace

extern "C" __declspec(dllexport) std::uint32_t __cdecl
SunwardNoIntroConfigure(const wchar_t* root) noexcept {
    // All values are published together. A failed reload explicitly disarms
    // the previous signature, so an outdated video cannot be skipped.
    std::lock_guard<std::mutex> guard(signature_mutex);
    signature = {};
    try {
        if (!root || !*root) return 0;
        const std::filesystem::path game_root(root);
        if (!game_root.is_absolute()) return 0;
        const auto ini = game_root / L"scripts" / L"SunwardNoIntro.ini";
        if (configuration::read_uint32(ini, L"Intro", L"Enabled", 1, 0, 1) != 1)
            return 0;
        signature.width = configuration::read_uint32(ini, L"Intro", L"Width", 0);
        signature.height = configuration::read_uint32(ini, L"Intro", L"Height", 0);
        signature.frames = configuration::read_uint32(ini, L"Intro", L"Frames", 0);
        signature.rate = configuration::read_uint32(ini, L"Intro", L"FrameRate", 0);
        signature.divisor = configuration::read_uint32(ini, L"Intro", L"FrameRateDiv", 0);
        signature.armed = signature.width && signature.height && signature.frames
            && signature.rate && signature.divisor;
        return 1; // Observation-only mode is a valid early policy.
    } catch (...) {
        signature = {};
        return 0;
    }
}

extern "C" __declspec(dllexport) std::uint32_t __cdecl
SunwardNoIntroShouldSkip(std::uint32_t width, std::uint32_t height,
    std::uint32_t frames, std::uint32_t rate, std::uint32_t divisor,
    std::uint32_t looping) noexcept {
    std::lock_guard<std::mutex> guard(signature_mutex);
    if (!signature.armed || signature.consumed || looping || width != signature.width
        || height != signature.height || frames != signature.frames
        || rate != signature.rate || divisor != signature.divisor)
        return 0;
    signature.consumed = true;
    return 1;
}

extern "C" __declspec(dllexport) std::uint32_t __cdecl SunwardScriptAbi() noexcept {
    return SUNWARD_SCRIPT_ABI;
}

extern "C" __declspec(dllexport) std::int32_t __cdecl
SunwardScriptInit(const SunwardScriptHostV1* host) noexcept {
    const sunward::sdk::Host view(host);
    const auto checked = view.require_size(
        offsetof(SunwardScriptHostV1, log) + sizeof(host->log));
    if (checked != SUNWARD_OK) return checked;
    {
        std::lock_guard<std::mutex> guard(signature_mutex);
        (void)view.log(signature.armed
            ? L"NoIntro: exact one-shot signature armed"
            : L"NoIntro: observation only, no matching signature configured");
    }
    view.log_game_identity(L"NoIntro");
    view.log_game_integration(L"NoIntro");
    const auto file = configuration::adjacent_path(&module_anchor, L"SunwardNoIntro.ini");
    if (configuration::create_if_missing(file, defaults)
        == configuration::CreateResult::unavailable)
        (void)view.log(L"NoIntro: configuration unavailable; current policy remains unchanged");
    return SUNWARD_OK;
}

extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown() noexcept {
    // The early Bink callback remains in the runtime after the ordinary Hook
    // lifecycle. Do not invalidate the early policy merely due to ASI Shutdown.
}
