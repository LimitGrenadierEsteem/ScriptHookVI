#pragma once

#include "sunward_script_hook.h"
#include <cstdint>
#include <filesystem>
#include <string>

namespace sunward::game_version {

struct Version final {
    std::uint16_t file[4]{};
    std::uint16_t product[4]{};
    bool exists = false;
    bool has_resource = false;
};

// Reads the selected outer executable VERSIONINFO from the *file supplied by the
// runtime*, not from GetModuleFileName(nullptr) (which is the PC runtime).
// Missing/invalid resources are reported as unavailable, never as 0.0.0.0.
Version inspect(const std::filesystem::path& executable) noexcept;

SunwardGameIdentityV1 identity(const std::filesystem::path& executable,
    const Version& version, bool runtime_path) noexcept;

// One sanitized, bounded line suitable for ScriptHookVI.log. This is diagnostic
// data, not a license/release-version verifier.
std::wstring describe(const std::filesystem::path& executable, Version version) noexcept;

// Match only an exact runtime-reported guest hash, never a container version.
SunwardTitleVersionV1 running_title(const SunwardGameIntegrationV1& integration) noexcept;
std::wstring describe_title(const SunwardTitleVersionV1& title);

} // namespace sunward::game_version
