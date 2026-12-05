#include "game_version.h"
#include "sunward_script_hook.h"
#include "sunward/sdk/host.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winver.h>

#include <array>
#include <cwchar>
#include <vector>

namespace sunward::game_version {
namespace {
constexpr DWORD fixed_signature = 0xFEEF04BDu;
constexpr DWORD maximum_resource_bytes = 1024u * 1024u;

void split(DWORD high, DWORD low, std::uint16_t (&fields)[4]) noexcept {
    fields[0] = static_cast<std::uint16_t>(high >> 16);
    fields[1] = static_cast<std::uint16_t>(high);
    fields[2] = static_cast<std::uint16_t>(low >> 16);
    fields[3] = static_cast<std::uint16_t>(low);
}

std::wstring safe_name(const std::filesystem::path& exe) {
    std::wstring name = exe.filename().native();
    if (name.size() > 260) name.resize(260);
    for (auto& ch : name)
        if (ch < 32 || ch == 127 || ch == 0x2028 || ch == 0x2029) ch = L'_';
    return name.empty() ? L"(unknown)" : name;
}
} // namespace

Version inspect(const std::filesystem::path& executable) noexcept {
    Version result;
    try {
        WIN32_FILE_ATTRIBUTE_DATA attrs{};
        if (!GetFileAttributesExW(executable.c_str(), GetFileExInfoStandard, &attrs)
            || (attrs.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            return result;
        result.exists = true;
        DWORD ignored = 0;
        const DWORD length = GetFileVersionInfoSizeW(executable.c_str(), &ignored);
        if (!length || length > maximum_resource_bytes) return result;
        std::vector<std::uint8_t> bytes(length);
        if (!GetFileVersionInfoW(executable.c_str(), 0, length, bytes.data()))
            return result;
        void* value = nullptr;
        UINT value_bytes = 0;
        if (!VerQueryValueW(bytes.data(), L"\\", &value, &value_bytes)
            || !value || value_bytes < sizeof(VS_FIXEDFILEINFO))
            return result;
        const auto* fixed = static_cast<const VS_FIXEDFILEINFO*>(value);
        if (fixed->dwSignature != fixed_signature) return result;
        split(fixed->dwFileVersionMS, fixed->dwFileVersionLS, result.file);
        split(fixed->dwProductVersionMS, fixed->dwProductVersionLS, result.product);
        result.has_resource = true;
    } catch (...) {
        // Unavailable is distinct from a "0.0.0.0" file-version claim.
    }
    return result;
}

SunwardGameIdentityV1 identity(const std::filesystem::path& executable,
    const Version& version, bool runtime_path) noexcept {
    SunwardGameIdentityV1 out{};
    out.size = sizeof(out); out.version = 1;
    out.process_id = GetCurrentProcessId(); out.machine = SUNWARD_GAME_MACHINE_X64;
    if (version.exists) out.flags |= SUNWARD_GAME_EXE_EXISTS;
    if (version.has_resource) out.flags |= SUNWARD_GAME_VERSION_KNOWN;
    if (runtime_path) out.flags |= SUNWARD_GAME_RUNTIME_PATH;
    for (unsigned i=0; i!=4; ++i) {
        out.file_version[i]=version.file[i]; out.product_version[i]=version.product[i];
    }
    try { wcsncpy_s(out.executable, _countof(out.executable), safe_name(executable).c_str(), _TRUNCATE); }
    catch (...) {}
    return out;
}

std::wstring describe(const std::filesystem::path& executable, Version version) noexcept {
    try {
        const auto filename = safe_name(executable);
        auto result = std::wstring(L"Script Hook in-process game attachment: ");
        result += filename;
        result += L" | ExecutableFileVersion: ";
        result += sdk::version_text(version.file, version.has_resource);
        result += L" | ProductVersion: ";
        result += sdk::version_text(version.product, version.has_resource);
        result += version.has_resource
            ? L" | Source: selected executable PE VERSIONINFO"
            : version.exists ? L" | Reason: PE VERSIONINFO unavailable"
                             : L" | Reason: game executable not found";
        result += L" | Hook: " SUNWARD_HOOK_VERSION_TEXT L" | ABI: "
            + std::to_wstring(SUNWARD_SCRIPT_ABI) + L" | PID: "
            + std::to_wstring(GetCurrentProcessId()) + L" | Architecture: x64";
        return result;
    } catch (...) {
        return L"Script Hook in-process game attachment: version check unavailable";
    }
}

} // namespace sunward::game_version
