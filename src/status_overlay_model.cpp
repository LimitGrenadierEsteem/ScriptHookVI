#include "status_overlay_model.h"
#include "sunward/sdk/configuration.h"

#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <iterator>
#include <limits>

namespace sunward::status_overlay {
namespace {

constexpr auto maximum_ini_size = sdk::configuration::maximum_file_size;

struct NamedKey { const wchar_t* name; unsigned value; };
constexpr NamedKey named_keys[] = {
    {L"HOME", VK_HOME}, {L"END", VK_END}, {L"INSERT", VK_INSERT},
    {L"DELETE", VK_DELETE}, {L"PAGEUP", VK_PRIOR}, {L"PAGEDOWN", VK_NEXT},
    {L"PAUSE", VK_PAUSE}, {L"SPACE", VK_SPACE}, {L"ESCAPE", VK_ESCAPE},
    {L"TAB", VK_TAB}, {L"SCROLLLOCK", VK_SCROLL},
    {L"INS", VK_INSERT}, {L"DEL", VK_DELETE}, {L"PGUP", VK_PRIOR},
    {L"PGDN", VK_NEXT}, {L"ESC", VK_ESCAPE}
};

std::wstring key_label(unsigned value) {
    if (value >= VK_F1 && value <= VK_F24)
        return L"F" + std::to_wstring(value - VK_F1 + 1);
    if ((value >= L'A' && value <= L'Z') || (value >= L'0' && value <= L'9'))
        return std::wstring(1, static_cast<wchar_t>(value));
    for (const auto& key : named_keys)
        if (key.value == value) return key.name;
    return L"F3";
}

unsigned read_key(const std::filesystem::path& path, unsigned fallback) noexcept {
    wchar_t text[32]{};
    if (!sdk::configuration::read_value(path, L"Overlay", L"ToggleKey", text,
            std::size(text))) return fallback;
    const auto length = std::wcslen(text);
    wchar_t* begin = text;
    wchar_t* end = text + length;
    while (begin != end && (*begin == L' ' || *begin == L'\t')) ++begin;
    while (end != begin && (end[-1] == L' ' || end[-1] == L'\t')) --end;
    *end = L'\0';
    for (auto cursor = begin; cursor != end; ++cursor)
        if (*cursor >= L'a' && *cursor <= L'z') *cursor -= L'a' - L'A';
    if (end - begin == 1 && ((*begin >= L'A' && *begin <= L'Z')
            || (*begin >= L'0' && *begin <= L'9')))
        return static_cast<unsigned>(*begin);
    if (*begin == L'F' && end - begin >= 2 && end - begin <= 3
            && begin[1] >= L'1' && begin[1] <= L'9') {
        unsigned number = static_cast<unsigned>(begin[1] - L'0');
        if (end - begin == 3) {
            if (begin[2] < L'0' || begin[2] > L'9') return fallback;
            number = number * 10 + static_cast<unsigned>(begin[2] - L'0');
        }
        if (number >= 1 && number <= 24) return VK_F1 + number - 1;
    }
    for (const auto& key : named_keys)
        if (std::wcscmp(begin, key.name) == 0) return key.value;
    return fallback;
}

std::filesystem::path configuration_path(const wchar_t* directory) {
    if (!directory || !*directory || wcsnlen_s(directory, 32768) >= 32768) return {};
    std::filesystem::path root(directory);
    return root.is_absolute() ? root / L"ScriptHookVI.ini" : std::filesystem::path{};
}

std::string initial_configuration(const Settings& settings) {
    const auto key = key_label(settings.toggle_key);
    // key_label emits only the ASCII names/numbers supported by the INI parser.
    std::string ascii_key;
    ascii_key.reserve(key.size());
    for (const wchar_t character : key) ascii_key.push_back(static_cast<char>(character));
    return "; Script Hook VI 0.4.10 configuration.\r\n"
        "; Created beside ScriptHookVI.dll on successful initialization.\r\n"
        "; Edit this file, then restart the game. Existing files are preserved.\r\n"
        "; Missing or invalid values use built-in defaults.\r\n"
        "[Overlay]\r\n"
        "; 0 disables the panel; Hook and ASI modules remain active.\r\nEnabled="
        + std::to_string(settings.enabled ? 1 : 0)
        + "\r\n; 1 always shows rejected, quarantined and error counters.\r\nDetailed="
        + std::to_string(settings.detailed ? 1 : 0)
        + "\r\n; 1 shows ASI/task/service activity.\r\nShowActivity="
        + std::to_string(settings.show_activity ? 1 : 0)
        + "\r\n; 1 shows observed frame and input freshness.\r\nShowHealth="
        + std::to_string(settings.show_health ? 1 : 0)
        + "\r\n; Hide/show key: F1..F24, A..Z, 0..9, HOME, END, INSERT, DELETE,\r\n"
          "; PAGEUP, PAGEDOWN, PAUSE, SPACE, ESCAPE, TAB or SCROLLLOCK.\r\n"
          "; Input is accepted only while the game window has focus.\r\nToggleKey="
        + ascii_key
        + "\r\n; 0 starts hidden; ToggleKey still shows the panel.\r\nStartVisible="
        + std::to_string(settings.start_visible ? 1 : 0)
        + "\r\n; Distance from the client edge in DIP, 0..96. Default: 12.\r\nMargin="
        + std::to_string(settings.margin)
        + "\r\n; Card opacity, 96..255. Default: 224. Rounded corners stay transparent.\r\nOpacity="
        + std::to_string(settings.opacity)
        + "\r\n; Full unfold/collapse duration, 0..2000 ms. 0 is instant. Default: 200.\r\nAnimationDurationMs="
        + std::to_string(settings.animation_duration_ms)
        + "\r\n; unfold or fade; preserves rounded corners.\r\nAnimationMode="
        + (settings.animation_mode == sdk::RevealStyle::fade ? "fade" : "unfold") + "\r\n"
        + "\r\n[Console]\r\n; 0 disables the built-in Developer Console.\r\nEnabled="
        + std::to_string(settings.console_enabled?1:0) + "\r\n";
}

bool publish_new_configuration(const std::filesystem::path& path,
    const Settings& settings) {
    return sdk::configuration::create_if_missing(path, initial_configuration(settings))
        == sdk::configuration::CreateResult::created;
}

unsigned read_number(const std::filesystem::path& path, const wchar_t* key,
    unsigned fallback, unsigned minimum, unsigned maximum) noexcept {
    wchar_t text[32]{};
    if (!sdk::configuration::read_value(path, L"Overlay", key, text,
            std::size(text))) return fallback;
    const auto length = std::wcslen(text);

    // INI permits surrounding horizontal whitespace, but signs, suffixes,
    // fractions, exponent notation and integer wraparound are not accepted.
    const wchar_t* begin = text;
    const wchar_t* end = text + length;
    while (begin != end && (*begin == L' ' || *begin == L'\t')) ++begin;
    while (end != begin && (end[-1] == L' ' || end[-1] == L'\t')) --end;
    if (begin == end) return fallback;
    unsigned value = 0;
    for (auto cursor = begin; cursor != end; ++cursor) {
        if (*cursor < L'0' || *cursor > L'9') return fallback;
        const auto digit = static_cast<unsigned>(*cursor - L'0');
        if (value > (std::numeric_limits<unsigned>::max() - digit) / 10)
            return fallback;
        value = value * 10 + digit;
    }
    return value >= minimum && value <= maximum ? value : fallback;
}

sdk::RevealStyle read_style(const std::filesystem::path& path,
    sdk::RevealStyle fallback) noexcept {
    wchar_t text[32]{};
    if (!sdk::configuration::read_value(path, L"Overlay", L"AnimationMode",
            text, std::size(text))) return fallback;
    wchar_t* begin = text;
    wchar_t* end = text + std::wcslen(text);
    while (begin != end && (*begin == L' ' || *begin == L'\t')) ++begin;
    while (end != begin && (end[-1] == L' ' || end[-1] == L'\t')) --end;
    for (auto cursor = begin; cursor != end; ++cursor)
        *cursor = static_cast<wchar_t>(std::towupper(*cursor));
    const std::wstring mode(begin, end);
    if (mode == L"UNFOLD") return sdk::RevealStyle::unfold;
    if (mode == L"FADE") return sdk::RevealStyle::fade;
    return fallback;
}

std::wstring count_label(std::uint64_t value, std::uint64_t ceiling) {
    return value > ceiling ? std::to_wstring(ceiling) + L"+" : std::to_wstring(value);
}

std::wstring version_label() {
    constexpr auto version = SUNWARD_HOOK_VERSION;
    return L"v" + std::to_wstring((version >> 24) & 0xffu) + L"."
        + std::to_wstring((version >> 16) & 0xffu) + L"."
        + std::to_wstring((version >> 8) & 0xffu);
}

} // namespace

Settings load_settings(const wchar_t* config_directory) noexcept {
    Settings result;
    try {
        const auto path = configuration_path(config_directory);
        if (path.empty()) return result;
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes)
            || (attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return result;
        const auto bytes = (static_cast<std::uint64_t>(attributes.nFileSizeHigh) << 32)
            | attributes.nFileSizeLow;
        if (bytes > maximum_ini_size) return result;

        result.enabled = read_number(path, L"Enabled", 1, 0, 1) != 0;
        result.console_enabled = sdk::configuration::read_uint32(path,L"Console",L"Enabled",1,0,1)!=0;
        result.detailed = read_number(path, L"Detailed", 0, 0, 1) != 0;
        result.show_activity = read_number(path, L"ShowActivity", 1, 0, 1) != 0;
        result.show_health = read_number(path, L"ShowHealth", 1, 0, 1) != 0;
        result.start_visible = read_number(path, L"StartVisible", 1, 0, 1) != 0;
        result.toggle_key = read_key(path, result.toggle_key);
        result.margin = read_number(path, L"Margin", result.margin, 0, 96);
        result.opacity = read_number(path, L"Opacity", result.opacity, 96, 255);
        result.animation_duration_ms = read_number(path, L"AnimationDurationMs",
            result.animation_duration_ms, 0, 2000);
        result.animation_mode = read_style(path, result.animation_mode);
    } catch (...) {
        // Cosmetic settings must never prevent Script Hook initialization.
        return Settings{};
    }
    return result;
}

Settings prepare_settings(const wchar_t* module_directory,
    const wchar_t* legacy_game_directory) noexcept {
    const auto fallback = load_settings(legacy_game_directory);
    try {
        const auto path = configuration_path(module_directory);
        if (path.empty()) return fallback;
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES) return load_settings(module_directory);
        const auto error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
            return load_settings(module_directory);
        const auto directory_attributes = GetFileAttributesW(path.parent_path().c_str());
        if (directory_attributes == INVALID_FILE_ATTRIBUTES
            || !(directory_attributes & FILE_ATTRIBUTE_DIRECTORY)) return fallback;
        if (publish_new_configuration(path, fallback)) return load_settings(module_directory);
        // A concurrent creator may have won the create-only publication race.
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
            return load_settings(module_directory);
    } catch (...) {
        // Optional cosmetics must never make an otherwise loaded Hook fail.
    }
    return fallback;
}

StatusText describe(const SunwardHookStatsV2* stats, bool detailed,
    unsigned toggle_key, bool show_activity) {
    StatusText result;
    result.status = version_label() + L" | ABI " + std::to_wstring(SUNWARD_SCRIPT_ABI);
    result.hint = key_label(toggle_key) + L"  HIDE / SHOW";
    if (!stats || stats->v1.size < sizeof(SunwardHookStatsV1)
        || stats->v1.abi != SUNWARD_SCRIPT_ABI) {
        result.status += L" | STATUS UNAVAILABLE";
        result.summary = L"Waiting for host statistics";
        result.warning = true;
        return result;
    }

    const auto& base = stats->v1;
    const auto task_errors = base.size >= sizeof(SunwardHookStatsV2)
        ? stats->task_errors : 0;
    // A task exception increments both counters. Never count it twice.
    // max also tolerates observing the task increment before the callback one.
    const auto errors = std::max(base.callback_errors, task_errors);
    result.warning = base.rejected != 0 || base.quarantined != 0 || errors != 0;
    result.status += result.warning ? L" | CHECK LOG" : L" | LOADED";
    result.summary = L"Loaded " + count_label(base.loaded, 9999) + L" ASI | Tick-active "
        + count_label(base.tick_active, 9999);
    if (show_activity) {
        if (base.size >= sizeof(SunwardHookStatsV2)) {
            // Task counters are cumulative; never label as live queue depth.
            result.activity = L"Found " + count_label(base.discovered, 9999)
                + L" | Tasks " + count_label(stats->tasks_executed, 9999)
                + L"/" + count_label(stats->tasks_queued, 9999)
                + L" | Svc " + count_label(stats->services_called, 999);
        } else {
            // ABI-1 V1 hosts have no task/service extension.
            result.activity = L"Ticks " + count_label(base.ticks, 999999)
                + L" | Callbacks " + count_label(base.callbacks, 999999);
        }
    }
    if (detailed || result.warning) {
        result.detail = L"Rejected " + count_label(base.rejected, 99)
            + L" | Quarantined " + count_label(base.quarantined, 99)
            + L" | Errors " + count_label(errors, 99);
    }
    return result;
}

std::wstring describe_health(const SunwardHookStatsV3* stats) {
    if(!stats||stats->v2.v1.size<sizeof(*stats)||stats->v2.v1.abi!=SUNWARD_SCRIPT_ABI)
        return L"Frame / input: no telemetry";
    const auto flags=stats->session_flags;
    if(!(flags&SUNWARD_SESSION_ACTIVE))return L"Session: inactive";
    constexpr uint64_t fresh_ms=2500;
    const auto* frame=!(flags&SUNWARD_SESSION_FRAME_OBSERVED)?L"WAIT":
        stats->last_tick_age_ms>fresh_ms?L"STALE":L"LIVE";
    const auto* input=!(flags&SUNWARD_SESSION_INPUT_OBSERVED)?L"WAIT":
        stats->last_input_age_ms>fresh_ms?L"STALE":
        (flags&SUNWARD_SESSION_INPUT_AVAILABLE)?L"LIVE":L"UNAVAILABLE";
    return std::wstring(L"Frame: ")+frame+L" | Input: "+input;
}

} // namespace sunward::status_overlay
