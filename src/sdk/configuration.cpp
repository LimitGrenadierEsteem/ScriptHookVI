#include "sunward/sdk/configuration.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <iterator>
#include <string>

namespace sunward::sdk::configuration {
namespace {

wchar_t ascii_lower(wchar_t character) noexcept {
    return character >= L'A' && character <= L'Z' ? character + (L'a' - L'A') : character;
}

bool valid_filename(std::wstring_view name) noexcept {
    if (name.size() <= 4 || name.size() > maximum_name_length
        || name.back() == L' ' || name.back() == L'.') return false;
    const auto suffix = name.substr(name.size() - 4);
    if (suffix[0] != L'.' || ascii_lower(suffix[1]) != L'i'
        || ascii_lower(suffix[2]) != L'n' || ascii_lower(suffix[3]) != L'i') return false;
    for (const auto character : name)
        if (character < L' ' || std::wstring_view(L"<>:\"/\\|?*").find(character) != std::wstring_view::npos)
            return false;
    // Reject the common Win32 device aliases even when they have an extension.
    const auto base = name.substr(0, name.find(L'.'));
    wchar_t folded[4]{};
    if (base.size() <= 4) {
        for (std::size_t index = 0; index != base.size(); ++index) folded[index] = ascii_lower(base[index]);
        const std::wstring_view value(folded, base.size());
        if (value == L"con" || value == L"prn" || value == L"aux" || value == L"nul"
            || (value.size() == 4 && (value.substr(0, 3) == L"com" || value.substr(0, 3) == L"lpt")
                && value[3] >= L'1' && value[3] <= L'9')) return false;
    }
    return true;
}

bool valid_path(const std::filesystem::path& path) {
    const auto& text = path.native();
    return path.is_absolute() && text.size() < 32768
        && text.find(L'\0') == std::wstring::npos && valid_filename(path.filename().native());
}

bool valid_name(std::wstring_view name) noexcept {
    if (name.empty() || name.size() > maximum_name_length) return false;
    for (const auto character : name)
        if (character < L' ') return false;
    return true;
}

bool ordinary_file(DWORD attributes) noexcept {
    return attributes != INVALID_FILE_ATTRIBUTES
        && !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

} // namespace

std::filesystem::path adjacent_path(const void* module_anchor,
    std::wstring_view filename) noexcept {
    try {
        if (!module_anchor || !valid_filename(filename)) return {};
        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<const wchar_t*>(module_anchor), &module)) return {};
        std::wstring name(260, L'\0');
        for (;;) {
            const auto length = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
            if (!length) return {};
            if (length < name.size()) {
                name.resize(length);
                const auto result = std::filesystem::path(name).parent_path() / std::wstring(filename);
                return valid_path(result) ? result : std::filesystem::path{};
            }
            if (name.size() >= 32768) return {};
            name.resize(std::min<std::size_t>(name.size() * 2, 32768));
        }
    } catch (...) {
        return {};
    }
}

bool read_value(const std::filesystem::path& path, std::wstring_view section,
    std::wstring_view key, wchar_t* buffer, std::size_t capacity) noexcept {
    if (buffer && capacity) buffer[0] = L'\0';
    try {
        if (!buffer || capacity < 2 || capacity > maximum_value_capacity
            || !valid_name(section) || !valid_name(key) || !valid_path(path)) return false;
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes)
            || !ordinary_file(attributes.dwFileAttributes)) return false;
        const auto bytes = (static_cast<std::uint64_t>(attributes.nFileSizeHigh) << 32)
            | attributes.nFileSizeLow;
        if (bytes > maximum_file_size) return false;
        // string_view need not point at terminated storage; keep the validated,
        // bounded names alive until the Win32 call returns.
        const std::wstring section_name(section), key_name(key);
        // One extra character distinguishes a value that exactly fits the
        // caller's buffer from a truncated value, using a single file read.
        std::wstring value(capacity + 1, L'\0');
        const auto length = GetPrivateProfileStringW(section_name.c_str(), key_name.c_str(), L"",
            value.data(), static_cast<DWORD>(value.size()), path.c_str());
        if (!length || length >= capacity) {
            buffer[0] = L'\0';
            return false;
        }
        std::copy_n(value.data(), static_cast<std::size_t>(length) + 1, buffer);
        return true;
    } catch (...) {
        if (buffer && capacity) buffer[0] = L'\0';
        return false;
    }
}

CreateResult create_if_missing(const std::filesystem::path& path,
    std::string_view defaults) noexcept {
    try {
        if (!valid_path(path) || defaults.empty() || defaults.size() > maximum_file_size)
            return CreateResult::unavailable;
        const auto existing = GetFileAttributesW(path.c_str());
        if (existing != INVALID_FILE_ATTRIBUTES)
            return ordinary_file(existing) ? CreateResult::already_exists : CreateResult::unavailable;
        const auto error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND) return CreateResult::unavailable;
        const auto parent = GetFileAttributesW(path.parent_path().c_str());
        if (parent == INVALID_FILE_ATTRIBUTES || !(parent & FILE_ATTRIBUTE_DIRECTORY))
            return CreateResult::unavailable;
        static std::atomic<std::uint64_t> sequence{0};
        for (unsigned attempt = 0; attempt != 8; ++attempt) {
            const auto temporary = path.parent_path() / (L".sunward-sdk-configuration-"
                + std::to_wstring(GetCurrentProcessId()) + L"-"
                + std::to_wstring(GetCurrentThreadId()) + L"-"
                + std::to_wstring(GetTickCount64()) + L"-"
                + std::to_wstring(sequence.fetch_add(1, std::memory_order_relaxed)) + L".tmp");
            const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                const auto create_error = GetLastError();
                if (create_error == ERROR_FILE_EXISTS || create_error == ERROR_ALREADY_EXISTS) continue;
                return CreateResult::unavailable;
            }
            DWORD written = 0;
            const bool complete = WriteFile(file, defaults.data(), static_cast<DWORD>(defaults.size()),
                &written, nullptr) && written == defaults.size() && FlushFileBuffers(file);
            CloseHandle(file);
            const bool published = complete && MoveFileExW(temporary.c_str(), path.c_str(),
                MOVEFILE_WRITE_THROUGH); // Deliberately no REPLACE_EXISTING.
            if (published) return CreateResult::created;
            DeleteFileW(temporary.c_str()); // Only our successfully created temp.
            if (ordinary_file(GetFileAttributesW(path.c_str()))) return CreateResult::already_exists;
            return CreateResult::unavailable;
        }
    } catch (...) {
        // Cosmetic/user settings must never fail an otherwise loaded plugin.
    }
    return CreateResult::unavailable;
}

std::uint32_t read_uint32(const std::filesystem::path& path,
    std::wstring_view section, std::wstring_view key, std::uint32_t fallback,
    std::uint32_t minimum, std::uint32_t maximum) noexcept {
    if (minimum > maximum) return fallback;
    wchar_t text[32]{};
    if (!read_value(path, section, key, text, std::size(text))) return fallback;
    std::wstring_view digits(text);
    while (!digits.empty() && (digits.front() == L' ' || digits.front() == L'\t'))
        digits.remove_prefix(1);
    while (!digits.empty() && (digits.back() == L' ' || digits.back() == L'\t'))
        digits.remove_suffix(1);
    if (digits.empty()) return fallback;
    std::uint32_t value = 0;
    for (const wchar_t digit : digits) {
        if (digit < L'0' || digit > L'9') return fallback;
        const auto d = static_cast<std::uint32_t>(digit - L'0');
        if (value > ((std::numeric_limits<std::uint32_t>::max)() - d) / 10u)
            return fallback;
        value = value * 10u + d;
    }
    return value >= minimum && value <= maximum ? value : fallback;
}

bool equals_choice(std::wstring_view value, std::wstring_view choice) noexcept {
    while (!value.empty() && (value.front() == L' ' || value.front() == L'\t'))
        value.remove_prefix(1);
    while (!value.empty() && (value.back() == L' ' || value.back() == L'\t'))
        value.remove_suffix(1);
    if (value.size() != choice.size()) return false;
    for (std::size_t i = 0; i != value.size(); ++i)
        if (ascii_lower(value[i]) != ascii_lower(choice[i])) return false;
    return true;
}

} // namespace sunward::sdk::configuration
