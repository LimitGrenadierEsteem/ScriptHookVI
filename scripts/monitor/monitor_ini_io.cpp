#include "monitor_ini_io.h"
#include <iterator>

namespace sunward::performance_monitor::ini {
namespace {
constexpr wchar_t filename[] = L"SunwardPerformanceMonitor.ini";
int module_anchor = 0;

bool expected_path(const std::filesystem::path& path) noexcept {
    try { return path.is_absolute() && path.filename() == filename; }
    catch (...) { return false; }
}
} // namespace

std::filesystem::path adjacent_path() noexcept {
    return sdk::configuration::adjacent_path(&module_anchor, filename);
}

bool read_value(const std::filesystem::path& path, const wchar_t* key,
    wchar_t (&value)[32]) noexcept {
    value[0] = L'\0';
    if (!expected_path(path) || !key) return false;
    return sdk::configuration::read_value(path, L"Monitor", key, value, std::size(value));
}

CreateResult create_if_missing(const std::filesystem::path& path,
    std::string_view defaults) noexcept {
    if (!expected_path(path)) return CreateResult::unavailable;
    return sdk::configuration::create_if_missing(path, defaults);
}

} // namespace sunward::performance_monitor::ini
