#pragma once

#include "sunward_script_hook.h"
#include "sunward/sdk/overlay_controls.h"
#include <cstdint>
#include <string>

namespace sunward::status_overlay {

struct Settings {
    wchar_t game_version[48]{}; // verified title package version and short guest build hash
    wchar_t api_summary[64]{}; // verified guest import/adaptor summary
    bool enabled = true;
    bool console_enabled = true;
    bool detailed = false;
    bool show_activity = true;
    bool show_health = true;
    bool start_visible = true;
    unsigned toggle_key = 0x72; // F3; only foreground rising edges toggle.
    unsigned margin = 12; // Device-independent pixels, scaled with the game DPI.
    unsigned opacity = 224; // Card fill only; text remains legible.
    unsigned animation_duration_ms = 200; // 0 disables the transition.
    sunward::sdk::RevealStyle animation_mode = sunward::sdk::RevealStyle::unfold;
};

// Read-only <absolute config_directory>/ScriptHookVI.ini [Overlay].
// Missing, unreadable, oversized or malformed values retain their defaults.
// No current-directory fallback and no file creation are performed.
Settings load_settings(const wchar_t* config_directory) noexcept;

// Called once after successful host initialization, never from DllMain/Tick.
// Existing adjacent configuration wins and is left byte-for-byte unchanged.
// Otherwise publish a complete, commented INI beside the DLL without replacing
// another writer's file. Supported legacy game-directory values are preserved.
// Creation failure is nonfatal and retains the effective legacy/default values.
Settings prepare_settings(const wchar_t* module_directory,
    const wchar_t* legacy_game_directory) noexcept;

struct StatusText {
    std::wstring status;
    std::wstring summary;
    std::wstring activity;
    std::wstring detail;
    std::wstring hint;
    std::wstring game;
    std::wstring api;
    std::wstring health;
    bool warning = false;
};

// Formats an atomic, best-effort statistics snapshot. Loaded modules and active
// Tick handlers are separate counts, never rates. Warning details remain visible
// in compact mode. A null/invalid snapshot never produces invented zero metrics.
StatusText describe(const SunwardHookStatsV2* stats, bool detailed,
    unsigned toggle_key = 0x72, bool show_activity = true);

// Local callback freshness; it is not game FPS or proof of a stalled simulation.
std::wstring describe_health(const SunwardHookStatsV3* stats);

using VisibilityToggle = sunward::sdk::VisibilityToggle;
using RevealAnimation = sunward::sdk::RevealAnimation;

} // namespace sunward::status_overlay
