#include "monitor_module.h"
#include "monitor_settings.h"
#include "monitor_ini_io.h"
#include "sunward/sdk/host.h"

#include <cstddef>

namespace sunward::performance_monitor {
namespace {
SunwardMonitorControlFn control = nullptr;

void log_message(const SunwardScriptHostV1* host, const wchar_t* message) noexcept {
    (void)sunward::sdk::Host(host).log(message);
}

int32_t apply_settings(const SunwardScriptHostV1* host, const Settings& settings,
    bool& applied) {
    const sunward::sdk::Host api(host);
    SunwardMonitorApiV1 table{};
    const auto status = api.query_api(SUNWARD_MONITOR_API_NAME, 1, 0, table);
    if (status == SUNWARD_UNSUPPORTED) return SUNWARD_OK;
    if (status != SUNWARD_OK) return status;
    if (table.size < sizeof(table) || table.major != 1 || !table.configure)
        return SUNWARD_INVALID_ARGUMENT;
    const SunwardMonitorSettingsV1 configuration{sizeof(SunwardMonitorSettingsV1),
        SUNWARD_MONITOR_SETTINGS_VERSION, settings.detail_level, settings.dock_side};
    const auto configured = table.configure(api.module_context(), &configuration,
        sizeof(configuration));
    if (configured == SUNWARD_UNSUPPORTED) return SUNWARD_OK;
    if (configured != SUNWARD_OK) return configured;
    applied = true;
    return SUNWARD_OK;
}
} // namespace

int32_t initialize(const SunwardScriptHostV1* host,
    const std::filesystem::path& configuration_file) noexcept {
    const sunward::sdk::Host sdk_host(host);
    const auto checked = sdk_host.require_size(
        offsetof(SunwardScriptHostV1, monitor_control)
            + sizeof(SunwardMonitorControlFn));
    if (checked != SUNWARD_OK) return SUNWARD_NOT_READY;
    if (!host->monitor_control) return SUNWARD_NOT_READY;
    if (control) return SUNWARD_BUSY;
    try {
        const auto settings = load_settings(configuration_file);
        bool applied = false;
        const auto configured = apply_settings(host, settings, applied);
        if (configured != SUNWARD_OK) return configured;
        const auto enabled = sdk_host.monitor_control(true);
        if (enabled != SUNWARD_OK) return enabled;
        control = host->monitor_control;
        const auto created = ini::create_if_missing(configuration_file, default_configuration());
        if (created == ini::CreateResult::unavailable)
            log_message(host, L"Performance monitor configuration could not be created; effective settings remain active");
        if (!applied)
            log_message(host, L"Performance monitor display settings are unavailable in this host/runtime; legacy control is active");
        sdk_host.log_game_identity(L"Performance monitor");
    sdk_host.log_game_integration(L"Performance monitor");
        log_message(host, L"Performance monitor enabled by ASI");
        return SUNWARD_OK;
    } catch (...) {
        return SUNWARD_INTERNAL_ERROR;
    }
}

void shutdown() noexcept {
    const auto active = control;
    control = nullptr;
    try { if (active) active(0); } catch (...) { /* Never escape the ASI boundary. */ }
}

} // namespace sunward::performance_monitor
