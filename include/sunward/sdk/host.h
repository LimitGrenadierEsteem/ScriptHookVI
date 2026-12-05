#pragma once

#include "sunward_script_hook.h"
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <string>

namespace sunward::sdk {

inline const wchar_t* status_text(int32_t status) noexcept {
    switch(status){
    case SUNWARD_OK: return L"OK";
    case SUNWARD_INVALID_ARGUMENT: return L"INVALID_ARGUMENT";
    case SUNWARD_WRONG_THREAD: return L"WRONG_THREAD";
    case SUNWARD_BUSY: return L"BUSY";
    case SUNWARD_IO_ERROR: return L"IO_ERROR";
    case SUNWARD_NOT_READY: return L"NOT_READY";
    case SUNWARD_INTERNAL_ERROR: return L"INTERNAL_ERROR";
    case SUNWARD_UNSUPPORTED: return L"UNSUPPORTED";
    default: return L"UNKNOWN_STATUS";
    }
}

// Canonical numeric PE version; UNKNOWN never masquerades as 0.0.0.0.
inline std::wstring version_text(const uint16_t (&v)[4], bool known) {
    if (!known) return L"UNKNOWN";
    return std::to_wstring(v[0]) + L"." + std::to_wstring(v[1])
        + L"." + std::to_wstring(v[2]) + L"." + std::to_wstring(v[3]);
}

inline const wchar_t* module_state_text(uint32_t state) noexcept {
    switch(state){
    case SUNWARD_MODULE_DISCOVERED:return L"DISCOVERED";
    case SUNWARD_MODULE_LOAD_FAILED:return L"LOAD_FAILED";
    case SUNWARD_MODULE_ABI_REJECTED:return L"ABI_REJECTED";
    case SUNWARD_MODULE_INIT_FAILED:return L"INIT_FAILED";
    case SUNWARD_MODULE_ACTIVE:return L"ACTIVE";
    case SUNWARD_MODULE_TICK_DISABLED:return L"TICK_DISABLED";
    case SUNWARD_MODULE_UNLOADED:return L"UNLOADED";
    case SUNWARD_MODULE_QUARANTINED:return L"QUARANTINED";
    case SUNWARD_MODULE_DISABLED:return L"DISABLED";
    case SUNWARD_MODULE_DEPENDENCY_FAILED:return L"DEPENDENCY_FAILED";
    case SUNWARD_MODULE_GAME_VERSION_REJECTED:return L"GAME_VERSION_REJECTED";
    default:return L"UNKNOWN";
    }
}

// Borrowed ABI-1 view, not an owning connection. The host table/context must
// remain alive and unchanged through the call. Reset stored views in Shutdown;
// never use them after the module is stopped or unloaded. This wrapper does
// not grant worker-thread access: each SDK callback retains its own thread and
// active-callback rules. A queried table borrows the same lifetime/context.
class Host final {
public:
    Host() noexcept = default;
    explicit Host(const SunwardScriptHostV1* host) noexcept : host_(host) {}

    int32_t status() const noexcept {
        if (!host_) return SUNWARD_NOT_READY;
        if (host_->size < offsetof(SunwardScriptHostV1, abi) + sizeof(host_->abi))
            return SUNWARD_INVALID_ARGUMENT;
        return host_->abi == SUNWARD_SCRIPT_ABI ? SUNWARD_OK : SUNWARD_UNSUPPORTED;
    }
    explicit operator bool() const noexcept { return status() == SUNWARD_OK; }

    // Minimum-table guard for mandatory ABI-1 fields. Borrowed host storage
    // is never read past its declared size.
    int32_t require_size(std::size_t minimum_size) const noexcept {
        const auto ready = status();
        if (ready != SUNWARD_OK) return ready;
        return host_->size >= minimum_size ? SUNWARD_OK : SUNWARD_INVALID_ARGUMENT;
    }

    uint64_t capabilities() const noexcept {
        return contains(offsetof(SunwardScriptHostV1, capabilities) + sizeof(host_->capabilities))
            ? host_->capabilities : 0;
    }
    bool supports(uint64_t required) const noexcept {
        return status() == SUNWARD_OK && (capabilities() & required) == required;
    }
    void* module_context() const noexcept {
        return contains(offsetof(SunwardScriptHostV1, module_context) + sizeof(host_->module_context))
            ? host_->module_context : nullptr;
    }

    // Missing optional callbacks/capabilities return UNSUPPORTED. Other host
    // status values pass through unchanged. C++ exceptions never escape these
    // wrappers; invalid native pointers/access violations are not recoverable.
    int32_t log(const wchar_t* message) const noexcept {
        decltype(host_->log) function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::log,
            offsetof(SunwardScriptHostV1, log) + sizeof(function), 0, function);
        if (ready != SUNWARD_OK) return ready;
        if (!message) return SUNWARD_INVALID_ARGUMENT;
        return invoke([&] { function(message); return SUNWARD_OK; });
    }

    int32_t game_identity(SunwardGameIdentityV1& output) const noexcept {
        output = {};
        SunwardGetGameIdentityFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::get_game_identity,
            offsetof(SunwardScriptHostV1, get_game_identity) + sizeof(function),
            SUNWARD_CAP_GAME_IDENTITY, function);
        if (ready != SUNWARD_OK) return ready;
        const auto result = invoke([&] { return function(&output, sizeof(output)); });
        if (result != SUNWARD_OK) { output = {}; return result; }
        if (output.size < sizeof(output) || output.version != 1) {
            output = {}; return SUNWARD_UNSUPPORTED;
        }
        return SUNWARD_OK;
    }

    // Running game version, not the legacy outer executable resource.
    int32_t title_version(SunwardTitleVersionV1& output) const noexcept {
        output={};
        SunwardGetTitleVersionFn function=nullptr;
        const auto ready=callback(&SunwardScriptHostV1::get_title_version,
            offsetof(SunwardScriptHostV1,get_title_version)+sizeof(function),
            SUNWARD_CAP_TITLE_VERSION,function);
        if(ready!=SUNWARD_OK)return ready;
        const auto result=invoke([&]{return function(&output,sizeof(output));});
        if(result!=SUNWARD_OK){output={};return result;}
        if(output.size<sizeof(output)||output.version!=1){output={};return SUNWARD_UNSUPPORTED;}
        return SUNWARD_OK;
    }

    // Shared startup diagnostic; old hosts never substitute the wrapper version.
    void log_game_identity(const wchar_t* plugin) const noexcept {
        try {
            SunwardTitleVersionV1 title{};
            const auto result=title_version(title);
            const auto line=std::wstring(plugin?plugin:L"Plugin")+L": game version "
                +version_text(title.package_version,result==SUNWARD_OK
                    && (title.flags&SUNWARD_TITLE_PACKAGE_VERSION_KNOWN));
            (void)log(line.c_str());
        } catch (...) {}
    }

    int32_t game_integration(SunwardGameIntegrationV1& output) const noexcept {
        output = {};
        SunwardGetGameIntegrationFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::get_game_integration,
            offsetof(SunwardScriptHostV1, get_game_integration) + sizeof(function),
            SUNWARD_CAP_GAME_INTEGRATION, function);
        if (ready != SUNWARD_OK) return ready;
        const auto result = invoke([&] { return function(&output, sizeof(output)); });
        if (result != SUNWARD_OK) { output = {}; return result; }
        if (output.size < sizeof(output) || output.version != SUNWARD_GAME_INTEGRATION_VERSION) {
            output = {}; return SUNWARD_UNSUPPORTED;
        }
        return SUNWARD_OK;
    }

    void log_game_integration(const wchar_t* plugin) const noexcept {
        try {
            SunwardGameIntegrationV1 info{};
            const auto result = game_integration(info);
            if (result != SUNWARD_OK) {
                (void)log((std::wstring(plugin ? plugin : L"Plugin")
                    + L": guest API integration report unavailable").c_str());
                return;
            }
            const auto total = static_cast<uint64_t>(info.imports_total)
                + info.dependency_imports_total;
            const auto missing = static_cast<uint64_t>(info.imports_missing)
                + info.dependency_imports_missing;
            const auto line = std::wstring(plugin ? plugin : L"Plugin")
                + L": guest imports " + std::to_wstring(total - missing)
                + L"/" + std::to_wstring(total) + L" resolved; feature mask "
                + std::to_wstring(info.features);
            (void)log(line.c_str());
        } catch (...) {}
    }

    void log_startup(const wchar_t* name) const noexcept {
        log_game_identity(name);
        log_game_integration(name);
    }

    int32_t module_diagnostics(uint32_t index, SunwardModuleDiagnosticsV1& output) const noexcept {
        output={};
        SunwardGetModuleDiagnosticsFn function=nullptr;
        const auto ready=callback(&SunwardScriptHostV1::get_module_diagnostics,
            offsetof(SunwardScriptHostV1,get_module_diagnostics)+sizeof(function),
            SUNWARD_CAP_MODULE_DIAGNOSTICS,function);
        if(ready!=SUNWARD_OK)return ready;
        const auto result=invoke([&]{return function(index,&output,sizeof(output));});
        if(result!=SUNWARD_OK){output={};return result;}
        if(output.size<sizeof(output)||output.version!=1){output={};return SUNWARD_UNSUPPORTED;}
        return SUNWARD_OK;
    }

    // Read-only callbacks only; no plugin context or mutable callbacks.
    // Caller owns this table and must join readers before host unload.
    int32_t copy_diagnostics(SunwardScriptHostV1& output) const noexcept {
        output={};
        const auto ready=status();
        if(ready!=SUNWARD_OK)return ready;
        output.size=sizeof(output);output.abi=SUNWARD_SCRIPT_ABI;
        auto copy=[&](auto field,size_t end,uint64_t cap,auto& target){
            if(callback(field,end,cap,target)==SUNWARD_OK)output.capabilities|=cap;
        };
        copy(&SunwardScriptHostV1::get_stats,
            offsetof(SunwardScriptHostV1,get_stats)+sizeof(output.get_stats),0,output.get_stats);
        copy(&SunwardScriptHostV1::get_title_version,
            offsetof(SunwardScriptHostV1,get_title_version)+sizeof(output.get_title_version),
            SUNWARD_CAP_TITLE_VERSION,output.get_title_version);
        copy(&SunwardScriptHostV1::get_game_integration,
            offsetof(SunwardScriptHostV1,get_game_integration)+sizeof(output.get_game_integration),
            SUNWARD_CAP_GAME_INTEGRATION,output.get_game_integration);
        copy(&SunwardScriptHostV1::get_module_diagnostics,
            offsetof(SunwardScriptHostV1,get_module_diagnostics)+sizeof(output.get_module_diagnostics),
            SUNWARD_CAP_MODULE_DIAGNOSTICS,output.get_module_diagnostics);
        return SUNWARD_OK;
    }

    int32_t monitor_control(bool enabled) const noexcept {
        SunwardMonitorControlFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::monitor_control,
            offsetof(SunwardScriptHostV1, monitor_control) + sizeof(function), 0, function);
        return ready == SUNWARD_OK
            ? invoke([&] { return function(enabled ? 1u : 0u); }) : ready;
    }

    int32_t get_stats(SunwardHookStatsV1& output) const noexcept {
        return stats(&output, sizeof(output));
    }
    int32_t get_stats(SunwardHookStatsV2& output) const noexcept {
        return stats(&output.v1, sizeof(output));
    }
    // Only a complete V3 tail certifies live session observations.
    int32_t get_stats(SunwardHookStatsV3& output) const noexcept {
        output={};
        const auto result=stats(&output.v2.v1,sizeof(output));
        if(result!=SUNWARD_OK){output={};return result;}
        if(output.v2.v1.size<sizeof(output)||output.v2.v1.abi!=SUNWARD_SCRIPT_ABI){
            output={};return SUNWARD_UNSUPPORTED;
        }
        return SUNWARD_OK;
    }

    int32_t get_stats(SunwardHookStatsV4& output) const noexcept {
        output={};
        const auto result=stats(&output.v3.v2.v1,sizeof(output));
        if(result!=SUNWARD_OK){output={};return result;}
        if(output.v3.v2.v1.size<sizeof(output)||output.v3.v2.v1.abi!=SUNWARD_SCRIPT_ABI
            ||output.input.size<sizeof(output.input)||output.input.version!=1){
            output={};return SUNWARD_UNSUPPORTED;
        }
        return SUNWARD_OK;
    }

    // The underlying callback returns a bool (0/1), rather than a status.
    // This overload returns status separately and clears the result on failure.
    int32_t is_game_thread(bool& result) const noexcept {
        result = false;
        SunwardIsGameThreadFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::is_game_thread,
            offsetof(SunwardScriptHostV1, is_game_thread) + sizeof(function),
            SUNWARD_CAP_GAME_THREAD, function);
        if (ready != SUNWARD_OK) return ready;
        return invoke([&]() -> int32_t {
            const auto value = function(host_->module_context);
            if (value != 0 && value != 1) return SUNWARD_INTERNAL_ERROR;
            result = value != 0;
            return SUNWARD_OK;
        });
    }

    // The caller owns task/service contexts and must keep them alive until the
    // host dispatches or cancels them. Callbacks themselves must not throw.
    int32_t enqueue_task(SunwardTaskFn task, void* context = nullptr,
        uint32_t priority = 0) const noexcept {
        SunwardEnqueueTaskFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::enqueue_task,
            offsetof(SunwardScriptHostV1, enqueue_task) + sizeof(function),
            SUNWARD_CAP_TASK_QUEUE, function);
        return ready == SUNWARD_OK
            ? invoke([&] { return function(host_->module_context, task, context, priority); }) : ready;
    }

    // The instance must outlive queued work; the host cancels it on unload.
    template<auto Method,class T>
    int32_t enqueue(T& instance,uint32_t priority=0) const noexcept {
        return enqueue_task(&member_task<Method,T>,&instance,priority);
    }

    int32_t register_service(const wchar_t* name, uint32_t version,
        SunwardServiceFn service, void* context = nullptr) const noexcept {
        SunwardRegisterServiceFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::register_service,
            offsetof(SunwardScriptHostV1, register_service) + sizeof(function),
            SUNWARD_CAP_SERVICES, function);
        return ready == SUNWARD_OK
            ? invoke([&] { return function(host_->module_context, name, version, service, context); }) : ready;
    }

    int32_t call_service(const wchar_t* name, uint32_t minimum_version,
        const void* request, uint32_t request_size, void* response,
        uint32_t response_size, uint32_t* actual_version = nullptr) const noexcept {
        SunwardCallServiceFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::call_service,
            offsetof(SunwardScriptHostV1, call_service) + sizeof(function),
            SUNWARD_CAP_SERVICES, function);
        return ready == SUNWARD_OK
            ? invoke([&] { return function(host_->module_context, name, minimum_version,
                request, request_size, response, response_size, actual_version); }) : ready;
    }

    int32_t input_snapshot(SunwardInputSnapshotV1& output) const noexcept {
        output={};
        SunwardGetInputSnapshotFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::get_input_snapshot,
            offsetof(SunwardScriptHostV1, get_input_snapshot) + sizeof(function),
            SUNWARD_CAP_INPUT, function);
        if(ready!=SUNWARD_OK)return ready;
        const auto result=invoke([&]{return function(host_->module_context,&output,sizeof(output));});
        if(result!=SUNWARD_OK){output={};return result;}
        if(output.size<sizeof(output)||output.version!=1||!output.available
            ||output.connected_pads>4||output.key_count>64){
            output={};return SUNWARD_UNSUPPORTED;
        }
        // Normalize even older producer tables so unused records never leak.
        output.size=sizeof(output);output.available=1;output.reserved=0;
        for(uint32_t i=output.connected_pads;i<4;++i)output.pads[i]={};
        for(uint32_t i=output.key_count;i<64;++i)output.keys[i]={};
        return SUNWARD_OK;
    }

    int32_t query_api(const wchar_t* name, uint32_t major, uint32_t minimum_minor,
        void* output, uint32_t output_size) const noexcept {
        SunwardQueryApiFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::query_api,
            offsetof(SunwardScriptHostV1, query_api) + sizeof(function),
            SUNWARD_CAP_EXTENSIONS, function);
        return ready == SUNWARD_OK
            ? invoke([&] { return function(host_->module_context, name, major,
                minimum_minor, output, output_size); }) : ready;
    }

    // Check the returned status before reading output, then validate the table's
    // version/size/function pointers according to that optional API's contract.
    template<class Table>
    int32_t query_api(const wchar_t* name, uint32_t major, uint32_t minimum_minor,
        Table& output) const noexcept {
        static_assert(std::is_standard_layout_v<Table> && std::is_trivially_copyable_v<Table>,
            "An SDK interface table must be a plain, trivially copyable layout");
        static_assert(sizeof(Table) <= (std::numeric_limits<uint32_t>::max)(), "SDK table is too large");
        return query_api(name, major, minimum_minor, static_cast<void*>(&output),
            static_cast<uint32_t>(sizeof(output)));
    }

    // Checked extension negotiation. Clears the entire output on any error.
    // The returned table borrows the same lifetime and callback restrictions.
    template<class Table, class... Members>
    int32_t extension(uint64_t capability,const wchar_t* name,uint32_t major,
        uint32_t minimum_minor,Table& output,Members... required) const noexcept {
        static_assert(std::is_standard_layout_v<Table> && std::is_trivially_copyable_v<Table>,
            "An extension must be a plain ABI table");
        static_assert(offsetof(Table,header)==0,"Expected a leading extension header");
        static_assert(sizeof...(Members)>0,"Specify the required callback members");
        output={};
        const auto ready=status();
        if(ready!=SUNWARD_OK)return ready;
        if(!supports(capability))return SUNWARD_UNSUPPORTED;
        const auto result=query_api(name,major,minimum_minor,output);
        if(result!=SUNWARD_OK){output={};return result;}
        if(output.header.size<sizeof(output)||output.header.major!=major
            ||output.header.minor<minimum_minor||!((output.*required)&&...)){
            output={};return SUNWARD_UNSUPPORTED;
        }
        return SUNWARD_OK;
    }

private:
    template<auto Method,class T>
    static void __cdecl member_task(void* context) {
        (static_cast<T*>(context)->*Method)();
    }
    const SunwardScriptHostV1* host_ = nullptr;

    bool contains(std::size_t end) const noexcept {
        return status() == SUNWARD_OK && host_->size >= end;
    }
    template<class Function>
    int32_t callback(Function SunwardScriptHostV1::* member, std::size_t end,
        uint64_t required, Function& output) const noexcept {
        const auto ready = status();
        if (ready != SUNWARD_OK) return ready;
        if (host_->size < end || (required && !supports(required))) return SUNWARD_UNSUPPORTED;
        output = host_->*member;
        return output ? SUNWARD_OK : SUNWARD_UNSUPPORTED;
    }
    template<class Call>
    static int32_t invoke(Call&& call) noexcept {
        try { return call(); }
        catch (...) { return SUNWARD_INTERNAL_ERROR; }
    }
    int32_t stats(SunwardHookStatsV1* output, uint32_t size) const noexcept {
        SunwardGetStatsFn function = nullptr;
        const auto ready = callback(&SunwardScriptHostV1::get_stats,
            offsetof(SunwardScriptHostV1, get_stats) + sizeof(function), 0, function);
        return ready == SUNWARD_OK ? invoke([&] { return function(output, size); }) : ready;
    }
};

} // namespace sunward::sdk
