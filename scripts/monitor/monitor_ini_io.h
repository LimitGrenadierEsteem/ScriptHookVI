#pragma once

#include <filesystem>
#include <string_view>
#include "sunward/sdk/configuration.h"

namespace sunward::performance_monitor::ini {

// Resolves the containing ASI module, never the executable or current directory.
std::filesystem::path adjacent_path() noexcept;

// Bounded [Monitor] value reader. This never creates or modifies the file.
// Returns false for missing, inaccessible, oversized or truncated input.
bool read_value(const std::filesystem::path& path, const wchar_t* key,
    wchar_t (&value)[32]) noexcept;

using CreateResult = sunward::sdk::configuration::CreateResult;

// Publish commented defaults only after the ASI has successfully enabled its
// monitor. Existing bytes always win, including a concurrent creator's file.
// The defaults are ASCII/UTF-8 without a BOM; use ASCII comments/values for the
// native Windows INI reader. No parent directories are created.
CreateResult create_if_missing(const std::filesystem::path& path,
    std::string_view defaults) noexcept;

} // namespace sunward::performance_monitor::ini
