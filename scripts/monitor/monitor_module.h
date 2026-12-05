#pragma once

#include "sunward_script_hook.h"
#include <filesystem>

namespace sunward::performance_monitor {

// Internal, game-thread lifecycle shared by the ASI wrapper and a fake-host
// probe. The public ABI is unchanged; this path argument is not exported.
int32_t initialize(const SunwardScriptHostV1* host,
    const std::filesystem::path& configuration_file) noexcept;
void shutdown() noexcept;

} // namespace sunward::performance_monitor
