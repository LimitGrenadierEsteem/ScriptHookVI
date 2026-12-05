#pragma once

#include "sunward_monitor.h"
#include <filesystem>
#include <string_view>

namespace sunward::performance_monitor {

struct Settings {
    uint32_t detail_level = SUNWARD_MONITOR_DETAILED;
    uint32_t dock_side = SUNWARD_MONITOR_RIGHT;
};

// Read once during ASI initialization. Unsupported/missing values fall back
// independently; no file is created by the reader.
Settings load_settings(const std::filesystem::path& path) noexcept;
Settings parse_settings(std::wstring_view detail, std::wstring_view dock) noexcept;
std::string_view default_configuration() noexcept;

} // namespace sunward::performance_monitor
