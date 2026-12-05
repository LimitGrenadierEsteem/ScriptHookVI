#pragma once
#include <sunward/sdk/host.h>
#include <sunward_extensions.h>
#include <sunward/sdk/result.h>
#include <sunward/sdk/input.h>
namespace sunward::sdk {
enum class EvidenceKind { callback, snapshot, adapter, binding, export_symbol };
struct FeatureDescriptor { uint64_t bit; const wchar_t* name; EvidenceKind kind; };
inline constexpr FeatureDescriptor game_features[]={
    {SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK,L"ORIGIN frame callback",EvidenceKind::callback},
    {SUNWARD_GAME_FEATURE_INPUT_SNAPSHOT,L"input snapshot",EvidenceKind::snapshot},
    {SUNWARD_GAME_FEATURE_SCALEFORM_UI,L"Scaleform UI",EvidenceKind::adapter},
    {SUNWARD_GAME_FEATURE_NATIVE_INPUT,L"native input",EvidenceKind::adapter},
    {SUNWARD_GAME_FEATURE_PROMPTS,L"prompt adapter",EvidenceKind::adapter},
    {SUNWARD_GAME_FEATURE_NATIVE_FRONTEND,L"native frontend probe",EvidenceKind::adapter},
    {SUNWARD_GAME_FEATURE_PC_MEMORY,L"pcvm memory API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_GRAPHICS,L"pcgfx D3D12 API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_DSP,L"pcds DSP API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_STORAGE,L"pcio storage API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_OPUS,L"pcop Opus API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_AUDIO,L"pcau audio API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_TEXTURE,L"pctex texture API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_BVH,L"PcBvhBuilder API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_FIDELITYFX,L"PcFidelityFX API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_VIDEO,L"BinkPcBridge API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_HTTP,L"libHttpClient API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_GAMEINPUT,L"GameInput API",EvidenceKind::binding},
    {SUNWARD_GAME_FEATURE_PC_ALLOCATION_HOOKS,L"__PcAllocationHooks__ export",EvidenceKind::export_symbol}
};
inline const wchar_t* evidence_text(const FeatureDescriptor& feature,
    const SunwardGameIntegrationV1* report,const SunwardHookStatsV3* stats=nullptr) noexcept {
    if(feature.kind==EvidenceKind::snapshot&&stats
        &&(stats->session_flags&SUNWARD_SESSION_ACTIVE)
        &&(stats->session_flags&SUNWARD_SESSION_INPUT_OBSERVED))
        return L"OBSERVED (snapshot publication)";
    if(!report||report->size<sizeof(*report)||report->version!=1
        ||!(report->flags&SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE))return L"UNKNOWN";
    if(!(report->features&feature.bit))return L"NOT REPORTED";
    switch(feature.kind){
    case EvidenceKind::callback:return L"OBSERVED (runtime report)";
    case EvidenceKind::snapshot:return L"REPORTED (not observed)";
    case EvidenceKind::adapter:return L"ADAPTER INSTALLED";
    case EvidenceKind::binding:return L"IMPORT BOUND";
    case EvidenceKind::export_symbol:return L"EXPORT PRESENT";
    }
    return L"UNKNOWN";
}
class Game final {
public:
    explicit Game(Host host) noexcept : host_(host) {}
    int32_t version(SunwardTitleVersionV1& out) const noexcept{return host_.title_version(out);}
    int32_t integration(SunwardGameIntegrationV1& out) const noexcept{return host_.game_integration(out);}
    int32_t input_health(SunwardInputHealthV1& out) const noexcept{
        out={};SunwardHookStatsV4 stats{};
        const auto result=host_.get_stats(stats);
        if(result!=SUNWARD_OK)return result;
        if(!(stats.v3.session_flags&SUNWARD_SESSION_ACTIVE))return SUNWARD_NOT_READY;
        out=stats.input;return SUNWARD_OK;
    }
    int32_t frame(SunwardFrameContextV1& out) const noexcept{
        out={};
        const auto ready=host_.status();
        if(ready!=SUNWARD_OK)return ready;
        if(!host_.supports(SUNWARD_CAP_FRAME_CONTEXT))return SUNWARD_UNSUPPORTED;
        SunwardFrameApiV1 table{};
        const auto result=host_.extension(SUNWARD_CAP_FRAME_CONTEXT,SUNWARD_FRAME_API_NAME,
            1,0,table,&SunwardFrameApiV1::get_frame);
        if(result!=SUNWARD_OK)return result;
        try{
            const auto code=table.get_frame(host_.module_context(),&out,sizeof(out));
            if(code!=SUNWARD_OK){out={};return code;}
            if(out.size<sizeof(out)||out.version!=1
                ||(out.phase!=SUNWARD_FRAME_BEGIN&&out.phase!=SUNWARD_FRAME_END)
                ||out.input_health.size<sizeof(out.input_health)||out.input_health.version!=1
                ||out.input.size<sizeof(out.input)||out.input.version!=1
                ||out.input.connected_pads>4||out.input.key_count>64){
                out={};return SUNWARD_UNSUPPORTED;
            }
            return SUNWARD_OK;
        }catch(...){out={};return SUNWARD_INTERNAL_ERROR;}
    }
    Result<SunwardTitleVersionV1> version() const noexcept {
        Result<SunwardTitleVersionV1> r;r.code=version(r.value);return r;
    }
    Result<SunwardGameIntegrationV1> integration() const noexcept {
        Result<SunwardGameIntegrationV1> r;r.code=integration(r.value);return r;
    }
    Result<SunwardInputHealthV1> input_health() const noexcept {
        Result<SunwardInputHealthV1> r;r.code=input_health(r.value);return r;
    }
    Result<SunwardFrameContextV1> frame() const noexcept {
        Result<SunwardFrameContextV1> r;r.code=frame(r.value);return r;
    }
private:
    Host host_;
};
}
