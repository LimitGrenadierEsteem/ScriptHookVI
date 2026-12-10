#include "native_adapter.h"
#include "adapter_profiles.h"
#include "host_internal.h"
#include "game_session.h"
#include <cstring>

namespace sunward::host::native_adapter {
namespace {
SunwardNativeAdapterV1 registered{};
bool valid_digest(const char (&value)[65]) noexcept {
    if(value[64]!='\0')return false;
    bool nonzero=false;
    for(size_t i=0;i<64;++i){
        const auto c=value[i];
        if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
        nonzero|=c!='0';
    }
    return nonzero;
}
}
void reset() noexcept {registered={};}
bool readable() noexcept {
    return registered.size && (registered.evidence&SUNWARD_ADAPTER_READ_EVIDENCE)==SUNWARD_ADAPTER_READ_EVIDENCE;
}
bool writable(uint32_t mask) noexcept {
    return readable() && mask && (registered.supported_commands&mask)==mask &&
        (registered.evidence&SUNWARD_ADAPTER_WRITE_EVIDENCE)==SUNWARD_ADAPTER_WRITE_EVIDENCE;
}
int32_t register_adapter(const SunwardNativeAdapterV1* info) {
    constexpr uint32_t mask=SUNWARD_GAMEPLAY_COMMAND_MASK_POSITION|SUNWARD_GAMEPLAY_COMMAND_MASK_VELOCITY;
    if(!info || info->size<sizeof(*info) || info->version!=1 || !info->revision ||
        info->reserved0 || info->reserved1 ||
        (info->source!=SUNWARD_ADAPTER_SOURCE_SYNTHETIC && info->source!=SUNWARD_ADAPTER_SOURCE_NATIVE) ||
        (info->evidence&~SUNWARD_ADAPTER_WRITE_EVIDENCE) || (info->supported_commands&~mask) ||
        !valid_digest(info->build_blake3) || !valid_digest(info->evidence_sha256))
        return SUNWARD_INVALID_ARGUMENT;
    if(registered.size || ticks.load(std::memory_order_relaxed))return SUNWARD_BUSY;
    if((info->evidence&SUNWARD_ADAPTER_READ_EVIDENCE)!=SUNWARD_ADAPTER_READ_EVIDENCE ||
        (info->supported_commands && (info->evidence&SUNWARD_ADAPTER_WRITE_EVIDENCE)!=SUNWARD_ADAPTER_WRITE_EVIDENCE))
        return SUNWARD_NOT_READY;
    const auto integration=game_session::integration();
    if(!integration.size || !(integration.flags&SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE) ||
        !(integration.features&SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK))return SUNWARD_NOT_READY;
    if(std::memcmp(info->build_blake3,integration.build_blake3,65)!=0)return SUNWARD_UNSUPPORTED;
    // A caller-supplied digest/bitmask is an attestation, not proof.
    // No original title adapter has passed independent review yet.
    if(info->source==SUNWARD_ADAPTER_SOURCE_NATIVE){
        if((integration.flags&SUNWARD_GAME_INTEGRATION_SYNTHETIC_FIXTURE) ||
            !adapter_profiles::permits(*info))return SUNWARD_NOT_READY;
    }else if(!(integration.flags&SUNWARD_GAME_INTEGRATION_SYNTHETIC_FIXTURE))
        return SUNWARD_NOT_READY;
    registered=*info;
    registered.size=sizeof(registered);
    return SUNWARD_OK;
}
int32_t status(SunwardNativeAdapterStatusV1& out) {
    const auto integration=game_session::integration();
    if(!integration.size)return SUNWARD_NOT_READY;
    out={};out.size=sizeof(out);out.version=1;
    std::memcpy(out.build_blake3,integration.build_blake3,65);
    const auto* profile=adapter_profiles::find(integration.build_blake3);
    if(profile){
        out.profile_state=static_cast<uint32_t>(profile->state);
        if(profile->state==adapter_profiles::State::Approved){
            out.approved_evidence=profile->evidence;
            out.approved_commands=profile->commands;
        }
    }
    out.registered_source=registered.source;
    out.missing_read_evidence=SUNWARD_ADAPTER_READ_EVIDENCE&~out.approved_evidence;
    out.missing_write_evidence=SUNWARD_ADAPTER_WRITE_EVIDENCE&~out.approved_evidence;
    return SUNWARD_OK;
}
int32_t get(SunwardNativeAdapterV1& out) noexcept {
    out=registered;
    return registered.size?SUNWARD_OK:SUNWARD_NOT_READY;
}
}
extern "C" int32_t __cdecl SunwardHookRegisterNativeAdapter(const SunwardNativeAdapterV1* info){
    using namespace sunward::host;
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    const auto thread=owner.load(std::memory_order_acquire);
    if(!thread)return SUNWARD_NOT_READY;
    if(thread!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    try{return native_adapter::register_adapter(info);}catch(...){return SUNWARD_INTERNAL_ERROR;}
}
extern "C" int32_t __cdecl SunwardHookGetNativeAdapter(SunwardNativeAdapterV1* out,uint32_t size){
    using namespace sunward::host;
    if(!out || size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    *out={};
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    const auto thread=owner.load(std::memory_order_acquire);
    if(!thread)return SUNWARD_NOT_READY;
    if(thread!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    return native_adapter::get(*out);
}

extern "C" int32_t __cdecl SunwardHookGetNativeAdapterStatus(SunwardNativeAdapterStatusV1* out,uint32_t size){
    using namespace sunward::host;
    if(!out || size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    *out={};
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    const auto thread=owner.load(std::memory_order_acquire);
    if(!thread)return SUNWARD_NOT_READY;
    if(thread!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    try{return native_adapter::status(*out);}catch(...){return SUNWARD_INTERNAL_ERROR;}
}
