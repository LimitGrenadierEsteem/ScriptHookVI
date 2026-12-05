#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <filesystem>
#include <string_view>
#include <utility>

namespace sunward::sdk::configuration {

inline constexpr std::size_t maximum_file_size = 64 * 1024;
inline constexpr std::size_t maximum_name_length = 255;
inline constexpr std::size_t maximum_value_capacity = maximum_file_size + 1;

enum class CreateResult { created, already_exists, unavailable };

// Pass an address of a static object inside the intended ASI/DLL. The anchor
// identifies that module even if SDK code is linked into another module.
// filename must be a plain .ini leaf (case-insensitive extension), without
// separators, parent/drive escapes, embedded NUL or trailing spaces/dots.
// Failure returns an empty path; there is never a cwd/executable fallback.
std::filesystem::path adjacent_path(const void* module_anchor,
    std::wstring_view filename) noexcept;

// Read one value from an existing, absolute .ini path. Section/key names must
// be nonempty and bounded by maximum_name_length; embedded NUL/control chars
// are rejected. The caller owns buffer[capacity]; capacity includes the
// terminating NUL and must be 2..65537.
// Missing, inaccessible, oversized or truncated input returns false. On failure
// buffer[0] is NUL whenever buffer != nullptr and capacity != 0. No writes occur
// to the file. Typed parsing and default selection remain the plugin's choice.
bool read_value(const std::filesystem::path& path, std::wstring_view section,
    std::wstring_view key, wchar_t* buffer, std::size_t capacity) noexcept;

// Publish complete nonempty defaults (at most 64 KiB) without replacing any
// existing file or another creator's bytes. Use ASCII text for compatibility
// with the native Windows INI reader. No parent directories are created.
// Call once after successful plugin initialization, never from DllMain/Tick.
// Existing files may be read regardless of whether this call created them.
CreateResult create_if_missing(const std::filesystem::path& path,
    std::string_view defaults) noexcept;

// Strict unsigned decimal INI parser, shared by native ASIs. Missing, invalid,
// overflowed and out-of-range values return fallback; no locale conversions.
std::uint32_t read_uint32(const std::filesystem::path& path,
    std::wstring_view section, std::wstring_view key, std::uint32_t fallback,
    std::uint32_t minimum = 0,
    std::uint32_t maximum = (std::numeric_limits<std::uint32_t>::max)()) noexcept;

// Case-insensitive ASCII value comparison with outer ASCII whitespace trim.
bool equals_choice(std::wstring_view value, std::wstring_view choice) noexcept;


// Own the file path once and use the same validated, create-only operations.
// A missing/invalid path remains unavailable; no CWD fallback.
class File final {
public:
    explicit File(std::filesystem::path path = {}) noexcept : path_(std::move(path)) {}
    static File adjacent(const void* anchor, std::wstring_view filename) noexcept {
        return File(adjacent_path(anchor, filename));
    }
    const std::filesystem::path& path() const noexcept { return path_; }
    CreateResult create_defaults(std::string_view defaults) const noexcept {
        return create_if_missing(path_, defaults);
    }
    template<std::size_t N>
    bool read(std::wstring_view section, std::wstring_view key,
        wchar_t (&value)[N]) const noexcept {
        static_assert(N >= 2 && N <= maximum_value_capacity, "Invalid INI buffer size");
        return read_value(path_, section, key, value, N);
    }
    uint32_t number(std::wstring_view section, std::wstring_view key,
        uint32_t fallback, uint32_t minimum = 0,
        uint32_t maximum = (std::numeric_limits<uint32_t>::max)()) const noexcept {
        return read_uint32(path_, section, key, fallback, minimum, maximum);
    }
    bool enabled(std::wstring_view section, std::wstring_view key,
        bool fallback = true) const noexcept {
        return number(section, key, fallback ? 1u : 0u, 0u, 1u) != 0;
    }
private:
    std::filesystem::path path_;
};

} // namespace sunward::sdk::configuration
