#include "monitor/monitor_ini_io.h"
#include "monitor/monitor_module.h"
#include "monitor/monitor_settings.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace monitor = sunward::performance_monitor;
static unsigned checks = 0;
#define REQUIRE(expression) do { ++checks; \
    if (!(expression)) throw std::runtime_error("FAIL monitor configuration: " #expression); \
} while (false)

static_assert(sizeof(SunwardMonitorSettingsV1) == 16, "settings ABI size");
static_assert(sizeof(SunwardMonitorApiV1) == 24, "monitor table ABI size on x64");

struct Fixture {
    fs::path directory;
    Fixture() {
        static std::atomic<unsigned> sequence{0};
        directory = fs::temp_directory_path() / (L"SunwardMonitor-config-"
            + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64())
            + L"-" + std::to_wstring(sequence.fetch_add(1)));
        REQUIRE(fs::create_directory(directory));
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(directory, ignored);
    }
    fs::path file(const wchar_t* name) const {
        const auto root = directory / name;
        REQUIRE(fs::create_directory(root));
        return root / L"SunwardPerformanceMonitor.ini";
    }
};

void write_file(const fs::path& path, const std::string& bytes) {
    std::ofstream output(path, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    REQUIRE(bool(output));
}
std::string read_file(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(bool(input));
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
bool defaults(const monitor::Settings& settings) {
    return settings.detail_level == SUNWARD_MONITOR_DETAILED
        && settings.dock_side == SUNWARD_MONITOR_RIGHT;
}

void settings_cases() {
    Fixture fixture;
    const auto path = fixture.file(L"\u041d\u0430\u0441\u0442\u0440\u043e\u0439\u043a\u0438");
    REQUIRE(defaults(monitor::load_settings(path)));
    REQUIRE(!fs::exists(path));
    REQUIRE(defaults(monitor::parse_settings(L"", L"")));
    REQUIRE(defaults(monitor::parse_settings(L"dEtAiLeD", L"RIGHT")));
    REQUIRE(monitor::parse_settings(L" basic ", L" left\t").detail_level == SUNWARD_MONITOR_BASIC);
    REQUIRE(monitor::parse_settings(L" basic ", L" left\t").dock_side == SUNWARD_MONITOR_LEFT);
    REQUIRE(monitor::parse_settings(L"STANDARD", L"right").detail_level == SUNWARD_MONITOR_STANDARD);
    for (const auto* invalid : {L"0", L"1", L"2", L"full", L"detail", L"basic-extra", L"basic\n"})
        REQUIRE(monitor::parse_settings(invalid, L"right").detail_level == SUNWARD_MONITOR_DETAILED);
    for (const auto* invalid : {L"0", L"1", L"top", L"leftwards", L"LEFT+RIGHT", L"left\n"})
        REQUIRE(monitor::parse_settings(L"basic", invalid).dock_side == SUNWARD_MONITOR_RIGHT);
    REQUIRE(monitor::parse_settings(L"unknown", L"left").dock_side == SUNWARD_MONITOR_LEFT);

    write_file(path, "; comments\r\n[mOnItOr]\r\nDeTaIlLeVeL= STANDARD \r\nDoCkSiDe= LeFt \r\n");
    auto settings = monitor::load_settings(path);
    REQUIRE(settings.detail_level == SUNWARD_MONITOR_STANDARD && settings.dock_side == SUNWARD_MONITOR_LEFT);
    const auto oversize = fixture.file(L"oversize");
    write_file(oversize, "[Monitor]\ndetailLevel=basic\ndockSide=left\n" + std::string(65536, 'x'));
    REQUIRE(defaults(monitor::load_settings(oversize)));
    const auto truncated = fixture.file(L"truncated");
    write_file(truncated, "[Monitor]\ndetailLevel=" + std::string(100, 'b') + "\ndockSide=left\n");
    settings = monitor::load_settings(truncated);
    REQUIRE(settings.detail_level == SUNWARD_MONITOR_DETAILED && settings.dock_side == SUNWARD_MONITOR_LEFT);
    const auto unrelated = fixture.file(L"unrelated");
    write_file(unrelated, "[AnotherPanel]\ndetailLevel=basic\ndockSide=left\n");
    REQUIRE(defaults(monitor::load_settings(unrelated)));
}

void creation_cases() {
    Fixture fixture;
    const auto path = fixture.file(L"created");
    REQUIRE(monitor::ini::create_if_missing(path, monitor::default_configuration())
        == monitor::ini::CreateResult::created);
    const auto bytes = read_file(path);
    REQUIRE(bytes.find("[Monitor]") != std::string::npos);
    REQUIRE(bytes.find("detailLevel=detailed") != std::string::npos);
    REQUIRE(bytes.find("dockSide=right") != std::string::npos);
    REQUIRE(bytes.find("F1") != std::string::npos && bytes.find("200 ms") != std::string::npos);
    REQUIRE(defaults(monitor::load_settings(path)));
    REQUIRE(monitor::ini::create_if_missing(path, "replacement")
        == monitor::ini::CreateResult::already_exists);
    REQUIRE(read_file(path) == bytes);

    const auto custom = fixture.file(L"custom");
    const std::string custom_bytes = "; preserve user comments and unknown sections\r\n"
        "[Monitor]\r\ndetailLevel=basic\r\ndockSide=left\r\n[User]\r\nCustom=keep\r\n";
    write_file(custom, custom_bytes);
    REQUIRE(SetFileAttributesW(custom.c_str(), FILE_ATTRIBUTE_READONLY));
    REQUIRE(monitor::ini::create_if_missing(custom, monitor::default_configuration())
        == monitor::ini::CreateResult::already_exists);
    REQUIRE(read_file(custom) == custom_bytes);
    REQUIRE(monitor::load_settings(custom).dock_side == SUNWARD_MONITOR_LEFT);
    REQUIRE(SetFileAttributesW(custom.c_str(), FILE_ATTRIBUTE_NORMAL));

    const auto missing = fixture.directory / L"absent" / L"SunwardPerformanceMonitor.ini";
    REQUIRE(monitor::ini::create_if_missing(missing, monitor::default_configuration())
        == monitor::ini::CreateResult::unavailable);
    REQUIRE(!fs::exists(missing.parent_path()));
    REQUIRE(monitor::ini::create_if_missing(L"SunwardPerformanceMonitor.ini", monitor::default_configuration())
        == monitor::ini::CreateResult::unavailable);
    const auto invalid = fixture.file(L"invalid-defaults");
    REQUIRE(monitor::ini::create_if_missing(invalid, std::string(65537, 'x'))
        == monitor::ini::CreateResult::unavailable);
    REQUIRE(!fs::exists(invalid));

    const auto raced = fixture.file(L"raced");
    monitor::ini::CreateResult first{}, second{};
    const std::string first_bytes = "[Monitor]\ndetailLevel=basic\ndockSide=left\n";
    const std::string second_bytes = "[Monitor]\ndetailLevel=standard\ndockSide=right\n";
    std::thread a([&] { first = monitor::ini::create_if_missing(raced, first_bytes); });
    std::thread b([&] { second = monitor::ini::create_if_missing(raced, second_bytes); });
    a.join(); b.join();
    REQUIRE((first == monitor::ini::CreateResult::created) != (second == monitor::ini::CreateResult::created));
    REQUIRE(first != monitor::ini::CreateResult::unavailable && second != monitor::ini::CreateResult::unavailable);
    const auto raced_bytes = read_file(raced);
    REQUIRE(raced_bytes == first_bytes || raced_bytes == second_bytes);
    size_t entries = 0;
    for (const auto& entry : fs::directory_iterator(raced.parent_path())) {
        REQUIRE(entry.path().filename() == L"SunwardPerformanceMonitor.ini");
        ++entries;
    }
    REQUIRE(entries == 1);

    const auto own = monitor::ini::adjacent_path();
    REQUIRE(own.is_absolute() && own.filename() == L"SunwardPerformanceMonitor.ini");
    wchar_t executable[32768]{};
    REQUIRE(GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable))));
    REQUIRE(own.parent_path() == fs::path(executable).parent_path());
}

struct FakeHost;
FakeHost* current = nullptr;
struct FakeHost {
    SunwardScriptHostV1 api{};
    SunwardMonitorSettingsV1 applied{};
    std::vector<uint32_t> controls;
    std::vector<std::string> events;
    unsigned queries = 0, configurations = 0, logs = 0;
    int32_t query_result = SUNWARD_OK, configure_result = SUNWARD_OK, enable_result = SUNWARD_OK;
    uint32_t table_size = sizeof(SunwardMonitorApiV1), table_major = 1;
    bool null_configure = false, throwing_log = false;

    FakeHost() {
        REQUIRE(current == nullptr);
        current = this;
        api.size = sizeof(api); api.abi = SUNWARD_SCRIPT_ABI;
        api.log = log; api.monitor_control = toggle;
        api.module_context = this; api.capabilities = SUNWARD_CAP_EXTENSIONS;
        api.query_api = query;
    }
    ~FakeHost() { monitor::shutdown(); current = nullptr; }
    static void __cdecl log(const wchar_t*) {
        ++current->logs;
        if (current->throwing_log) throw std::runtime_error("test logger failure");
    }
    static int32_t __cdecl toggle(uint32_t enabled) {
        REQUIRE(enabled <= 1);
        current->controls.push_back(enabled);
        current->events.emplace_back(enabled ? "enable" : "disable");
        return enabled ? current->enable_result : SUNWARD_OK;
    }
    static int32_t __cdecl configure(void* context, const SunwardMonitorSettingsV1* settings, uint32_t bytes) {
        REQUIRE(context == current && settings && bytes == sizeof(*settings));
        REQUIRE(settings->size == sizeof(*settings) && settings->version == SUNWARD_MONITOR_SETTINGS_VERSION);
        REQUIRE(settings->detail_level <= SUNWARD_MONITOR_DETAILED && settings->dock_side <= SUNWARD_MONITOR_RIGHT);
        ++current->configurations;
        current->events.emplace_back("configure");
        current->applied = *settings;
        return current->configure_result;
    }
    static int32_t __cdecl query(void* context, const wchar_t* name, uint32_t major,
        uint32_t minimum_minor, void* output, uint32_t bytes) {
        REQUIRE(context == current && name && std::wcscmp(name, SUNWARD_MONITOR_API_NAME) == 0);
        REQUIRE(major == 1 && minimum_minor == 0 && output && bytes == sizeof(SunwardMonitorApiV1));
        ++current->queries;
        current->events.emplace_back("query");
        if (current->query_result != SUNWARD_OK) return current->query_result;
        const SunwardMonitorApiV1 table{current->table_size, current->table_major, 0, 0,
            current->null_configure ? nullptr : configure};
        std::memcpy(output, &table, sizeof(table));
        return SUNWARD_OK;
    }
};

void lifecycle_cases() {
    Fixture fixture;
    {
        FakeHost host;
        const auto path = fixture.file(L"configured");
        REQUIRE(monitor::initialize(&host.api, path) == SUNWARD_OK);
        REQUIRE(host.applied.detail_level == SUNWARD_MONITOR_DETAILED && host.applied.dock_side == SUNWARD_MONITOR_RIGHT);
        REQUIRE((host.events == std::vector<std::string>{"query", "configure", "enable"}));
        REQUIRE(fs::is_regular_file(path));
        const auto other = fixture.file(L"duplicate-init");
        REQUIRE(monitor::initialize(&host.api, other) == SUNWARD_BUSY);
        REQUIRE(!fs::exists(other) && host.queries == 1);
        monitor::shutdown(); monitor::shutdown();
        REQUIRE((host.controls == std::vector<uint32_t>{1, 0}));
    }
    {
        FakeHost host;
        const auto path = fixture.file(L"custom-lifecycle");
        const std::string bytes = "; user bytes stay intact\n[Monitor]\ndetailLevel=basic\ndockSide=left\n";
        write_file(path, bytes);
        host.throwing_log = true;
        REQUIRE(monitor::initialize(&host.api, path) == SUNWARD_OK);
        REQUIRE(host.applied.detail_level == SUNWARD_MONITOR_BASIC && host.applied.dock_side == SUNWARD_MONITOR_LEFT);
        REQUIRE(read_file(path) == bytes && host.logs != 0);
    }
    for (unsigned mode = 0; mode != 5; ++mode) {
        FakeHost host;
        const auto path = fixture.file((L"fallback-" + std::to_wstring(mode)).c_str());
        if (mode == 0) host.api.size = offsetof(SunwardScriptHostV1, monitor_control) + sizeof(host.api.monitor_control);
        if (mode == 1) host.api.capabilities = 0;
        if (mode == 2) host.api.query_api = nullptr;
        if (mode == 3) host.query_result = SUNWARD_UNSUPPORTED;
        if (mode == 4) host.configure_result = SUNWARD_UNSUPPORTED;
        REQUIRE(monitor::initialize(&host.api, path) == SUNWARD_OK);
        REQUIRE(fs::is_regular_file(path));
        REQUIRE(host.queries == (mode >= 3 ? 1u : 0u));
        REQUIRE(host.configurations == (mode == 4 ? 1u : 0u));
        monitor::shutdown();
        REQUIRE((host.controls == std::vector<uint32_t>{1, 0}));
    }
    for (unsigned mode = 0; mode != 9; ++mode) {
        FakeHost host;
        const auto path = fixture.file((L"rejected-" + std::to_wstring(mode)).c_str());
        int32_t expected = SUNWARD_NOT_READY;
        if (mode == 0) host.api.monitor_control = nullptr;
        if (mode == 1) host.api.size = offsetof(SunwardScriptHostV1, monitor_control) + sizeof(host.api.monitor_control) - 1;
        if (mode == 2) host.api.abi = SUNWARD_SCRIPT_ABI + 1;
        if (mode == 3) host.query_result = SUNWARD_NOT_READY;
        if (mode == 4) { host.configure_result = SUNWARD_WRONG_THREAD; expected = SUNWARD_WRONG_THREAD; }
        if (mode == 5) { host.enable_result = SUNWARD_IO_ERROR; expected = SUNWARD_IO_ERROR; }
        if (mode == 6) { host.table_size = sizeof(SunwardMonitorApiV1) - 1; expected = SUNWARD_INVALID_ARGUMENT; }
        if (mode == 7) { host.table_major = 2; expected = SUNWARD_INVALID_ARGUMENT; }
        if (mode == 8) { host.null_configure = true; expected = SUNWARD_INVALID_ARGUMENT; }
        REQUIRE(monitor::initialize(&host.api, path) == expected);
        REQUIRE(!fs::exists(path));
        monitor::shutdown();
        REQUIRE(host.controls.size() == (mode == 5 ? 1u : 0u));
    }
    REQUIRE(monitor::initialize(nullptr, fixture.directory / L"SunwardPerformanceMonitor.ini") == SUNWARD_NOT_READY);
    {
        FakeHost host;
        const auto path = fixture.directory / L"nonexistent" / L"SunwardPerformanceMonitor.ini";
        REQUIRE(monitor::initialize(&host.api, path) == SUNWARD_OK);
        REQUIRE(!fs::exists(path.parent_path()));
        REQUIRE(host.logs >= 2);
    }
}
} // namespace

int main() {
    try {
        settings_cases(); creation_cases(); lifecycle_cases();
        std::cout << "monitor INI, lifecycle ordering, preserved bytes, concurrent creation, "
                     "versioned settings and legacy 0/1 fallback PASS (" << checks << " assertions)\n";
        return 0;
    } catch (const std::exception& error) {
        monitor::shutdown();
        std::cerr << error.what() << '\n';
        return 1;
    }
}
