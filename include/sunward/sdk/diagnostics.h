#pragma once
#include <sunward/sdk/host.h>
#include <sunward/sdk/result.h>
#include <vector>
#include <algorithm>
#include <iterator>
#include <utility>
namespace sunward::sdk {
// Hook observations, not proof of rendering/simulation or physical input.
enum class HealthState { unknown, inactive, waiting, unavailable, live, stale };
inline const wchar_t* health_text(HealthState state) noexcept {
    switch(state) {
    case HealthState::inactive:return L"INACTIVE";
    case HealthState::waiting:return L"WAIT";
    case HealthState::unavailable:return L"UNAVAILABLE";
    case HealthState::live:return L"LIVE";
    case HealthState::stale:return L"STALE";
    default:return L"UNKNOWN";
    }
}
struct SessionHealth {
    SunwardHookStatsV3 stats{};
    SunwardInputHealthV1 input{};
    bool has_input_health=false;
    bool active() const noexcept {return (stats.session_flags&SUNWARD_SESSION_ACTIVE)!=0;}
    HealthState frame_state(uint64_t limit=2500) const noexcept {
        if(!active())return HealthState::inactive;
        if(!(stats.session_flags&SUNWARD_SESSION_FRAME_OBSERVED))return HealthState::waiting;
        return age_state(stats.last_tick_age_ms,limit);
    }
    HealthState publication_state(uint64_t limit=2500) const noexcept {
        if(!active())return HealthState::inactive;
        if(!(stats.session_flags&SUNWARD_SESSION_INPUT_OBSERVED))return HealthState::waiting;
        if(!(stats.session_flags&SUNWARD_SESSION_INPUT_AVAILABLE))return HealthState::unavailable;
        return age_state(stats.last_input_age_ms,limit);
    }
    HealthState source_state(uint64_t limit=2500) const noexcept {
        if(!active())return HealthState::inactive;
        if(!has_input_health)return HealthState::unknown;
        if(!(input.flags&SUNWARD_INPUT_HEALTH_PUBLISHED))return HealthState::waiting;
        if(!(input.flags&SUNWARD_INPUT_HEALTH_AVAILABLE))return HealthState::unavailable;
        if(!(input.flags&SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED))return HealthState::unknown;
        return age_state(input.source_observed_age_ms,limit);
    }
private:
    static HealthState age_state(uint64_t age,uint64_t limit) noexcept {
        if(age==SUNWARD_SESSION_AGE_UNKNOWN)return HealthState::unknown;
        return age<=limit?HealthState::live:HealthState::stale;
    }
};
struct ModuleList {
    SunwardHookStatsV1 counters{}; // independently sampled aggregate counts
    uint64_t generation=0; // zero means no records
    bool truncated=false;
    std::vector<SunwardModuleDiagnosticsV1> records;
};
// Owns read-only callbacks, never a module context. The Hook DLL must
// outlive the reader; join all workers before unloading it.
class Diagnostics final {
public:
    explicit Diagnostics(Host host) noexcept : status_(host.copy_diagnostics(callbacks_)) {}
    int32_t status() const noexcept{return status_;}
    Result<SessionHealth> session() const noexcept {
        Result<SessionHealth> result;
        if(status_!=SUNWARD_OK){result.code=status_;return result;}
        const Host host(&callbacks_);
        SunwardHookStatsV4 full{};
        result.code=host.get_stats(full);
        if(result.code==SUNWARD_OK){
            result.value.stats=full.v3;
            result.value.input=full.input;
            result.value.has_input_health=true;
        }else if(result.code==SUNWARD_UNSUPPORTED){
            result.code=host.get_stats(result.value.stats);
        }
        if(!result)result.value={};
        return result;
    }
    Result<ModuleList> modules(uint32_t limit=64) const noexcept {
        Result<ModuleList> result;
        if(status_!=SUNWARD_OK){result.code=status_;return result;}
        if(!limit||limit>256){result.code=SUNWARD_INVALID_ARGUMENT;return result;}
        const Host host(&callbacks_);
        if(!host.supports(SUNWARD_CAP_MODULE_DIAGNOSTICS)){
            result.code=SUNWARD_UNSUPPORTED;return result;
        }
        SunwardHookStatsV1 counters{};
        result.code=host.get_stats(counters);
        if(result.code!=SUNWARD_OK)return result;
        if(counters.size<sizeof(counters)||counters.abi!=SUNWARD_SCRIPT_ABI){
            result.code=SUNWARD_UNSUPPORTED;return result;
        }
        try {
            ModuleList snapshot;
            snapshot.counters=counters;
            snapshot.truncated=counters.discovered>limit;
            const auto count=(std::min)(counters.discovered,limit);
            snapshot.records.reserve(count);
            for(uint32_t index=0;index<count;++index){
                SunwardModuleDiagnosticsV1 record{};
                const auto code=host.module_diagnostics(index,record);
                if(code!=SUNWARD_OK){
                    result.code=code==SUNWARD_INVALID_ARGUMENT?SUNWARD_BUSY:code;
                    return result;
                }
                if(record.module_count!=counters.discovered
                    ||(index&&snapshot.generation!=record.generation)){
                    result.code=SUNWARD_BUSY;return result;
                }
                if(record.info.v1.size<sizeof(record.info)
                    ||!terminated(record.info.v1.name)||!terminated(record.manifest_id)
                    ||!terminated(record.declared_version)){
                    result.code=SUNWARD_UNSUPPORTED;return result;
                }
                snapshot.generation=record.generation;
                snapshot.records.push_back(record);
            }
            result.value=std::move(snapshot);
            return result;
        }catch(...){result.value={};result.code=SUNWARD_INTERNAL_ERROR;return result;}
    }
private:
    template<size_t N>static bool terminated(const wchar_t (&text)[N]) noexcept{
        return std::find(std::begin(text),std::end(text),L'\0')!=std::end(text);
    }
    SunwardScriptHostV1 callbacks_{};
    int32_t status_;
};
}
