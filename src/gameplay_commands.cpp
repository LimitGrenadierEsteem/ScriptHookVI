#include "gameplay_commands.h"
#include "gameplay_bridge.h"
#include "game_session.h"
#include "native_adapter.h"
#include "host_internal.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sunward::host::gameplay_commands {
namespace {
struct Pending {
    size_t module_index;
    SunwardEntityHandleV1 target;
    SunwardRuntimeGameplayCommandV1 value;
};
std::array<Pending,SUNWARD_GAMEPLAY_COMMAND_CAPACITY> queue{};
size_t queued=0;
uint64_t armed_frame=0, armed_world=0, ticket_counter=0;
uint32_t supported=0;
bool finished=false;
uint32_t command_mask(uint32_t kind) noexcept {
    switch(kind) {
    case SUNWARD_GAMEPLAY_COMMAND_SET_POSITION: return SUNWARD_GAMEPLAY_COMMAND_MASK_POSITION;
    case SUNWARD_GAMEPLAY_COMMAND_SET_VELOCITY: return SUNWARD_GAMEPLAY_COMMAND_MASK_VELOCITY;
    default: return 0;
    }
}
int32_t access(void* context) noexcept {
    if (owner.load(std::memory_order_acquire)!=GetCurrentThreadId()) return SUNWARD_WRONG_THREAD;
    const auto* module=current_module;
    if (!module || module->host_api.module_context!=context ||
        !busy.load(std::memory_order_acquire) || !module->active.load(std::memory_order_acquire) ||
        module->phase!=ModulePhase::Active || !gameplay::available() || !armed_frame ||
        finished || current_frame_context().frame!=armed_frame) return SUNWARD_NOT_READY;
    return SUNWARD_OK;
}
int32_t __cdecl submit(void* context,const SunwardGameplayCommandV1* cmd,uint64_t* ticket) {
    if (!ticket) return SUNWARD_INVALID_ARGUMENT;
    *ticket=0;
    const auto status=access(context);
    if(status!=SUNWARD_OK)return status;
    if(!cmd || cmd->size<sizeof(*cmd) || cmd->version!=1 || cmd->reserved ||
        !std::isfinite(cmd->x) || !std::isfinite(cmd->y) || !std::isfinite(cmd->z))
        return SUNWARD_INVALID_ARGUMENT;
    const auto mask=command_mask(cmd->kind);
    if(!mask || !(supported&mask)) return SUNWARD_UNSUPPORTED;
    uint64_t lifetime=0;
    if(!gameplay::resolve_runtime(armed_frame,armed_world,cmd->target,lifetime))
        return SUNWARD_NOT_READY;
    const auto index=current_module->index;
    if(queued==queue.size() || std::count_if(queue.begin(),queue.begin()+queued,
        [index](const Pending& p){return p.module_index==index;})>=SUNWARD_GAMEPLAY_COMMANDS_PER_MODULE)
        return SUNWARD_BUSY;
    if(ticket_counter==UINT64_MAX)return SUNWARD_INTERNAL_ERROR;
    const auto id=++ticket_counter;
    queue[queued++]={index,cmd->target,{sizeof(SunwardRuntimeGameplayCommandV1),1,cmd->kind,0,
        id,armed_world,lifetime,armed_frame,cmd->x,cmd->y,cmd->z}};
    *ticket=id;
    return SUNWARD_OK;
}
bool module_active(size_t index) {
    const auto& modules=registry().modules;
    return std::any_of(modules.begin(),modules.end(),[index](const auto& module){
        return module && module->index==index && module->phase==ModulePhase::Active &&
            module->active.load(std::memory_order_acquire);
    });
}
}
void reset() noexcept {
    queued=0; armed_frame=armed_world=0; supported=0; finished=false;
}
void finish_frame(uint64_t frame,bool success) noexcept {
    if(!success || armed_frame!=frame){reset();return;}
    finished=true;
}
int32_t query(void* context,uint32_t major,uint32_t minor,void* out,uint32_t size) noexcept {
    const auto status=access(context);
    if(status!=SUNWARD_OK)return status;
    if(major!=1 || minor!=0)return SUNWARD_UNSUPPORTED;
    if(!out || size<sizeof(SunwardGameplayCommandsApiV1))return SUNWARD_INVALID_ARGUMENT;
    const SunwardGameplayCommandsApiV1 table{{sizeof(table),1,0,0},submit};
    std::memcpy(out,&table,sizeof(table));
    return SUNWARD_OK;
}
int32_t arm(const SunwardGameplayCommandAdmissionV1* info) {
    constexpr uint32_t mask=SUNWARD_GAMEPLAY_COMMAND_MASK_POSITION|SUNWARD_GAMEPLAY_COMMAND_MASK_VELOCITY;
    if(!info || info->size<sizeof(*info) || info->version!=1 || info->reserved ||
        !info->supported_mask || (info->supported_mask&~mask))return SUNWARD_INVALID_ARGUMENT;
    if(!native_adapter::writable(info->supported_mask))return SUNWARD_NOT_READY;
    const auto integration=game_session::integration();
    if(!integration.size || std::memcmp(info->build_blake3,integration.build_blake3,65)!=0)
        return SUNWARD_UNSUPPORTED;
    const auto current=ticks.load(std::memory_order_relaxed);
    if(current==UINT64_MAX)return SUNWARD_INTERNAL_ERROR;
    const auto frame=current+1;
    if(!gameplay::snapshot_matches(frame,info->world_generation))return SUNWARD_NOT_READY;
    if(armed_frame==frame)return SUNWARD_BUSY;
    reset();
    armed_frame=frame;armed_world=info->world_generation;supported=info->supported_mask;
    return SUNWARD_OK;
}
int32_t drain(SunwardRuntimeGameplayExecuteFn execute,void* context,SunwardGameplayDrainV1& out) {
    if(!execute)return SUNWARD_INVALID_ARGUMENT;
    const auto frame=ticks.load(std::memory_order_relaxed);
    if(!finished || !armed_frame || frame!=armed_frame ||
        !gameplay::snapshot_matches(armed_frame,armed_world)){reset();return SUNWARD_NOT_READY;}
    const auto batch_size=queued;
    // Consume the batch exactly once, even if an adapter fails.
    queued=0;finished=false;armed_frame=armed_world=0;supported=0;
    out.size=sizeof(out);out.version=1;
    for(size_t i=0;i<batch_size;++i){
        const auto& item=queue[i];
        uint64_t lifetime=0;
        if(!module_active(item.module_index) ||
            !gameplay::resolve_runtime(item.value.frame,item.value.world_generation,item.target,lifetime) ||
            lifetime!=item.value.lifetime_id){++out.rejected;continue;}
        int32_t result=SUNWARD_INTERNAL_ERROR;
        try{result=execute(context,&item.value);}
        catch(...){++out.failed;out.rejected+=static_cast<uint32_t>(batch_size-i-1);return SUNWARD_INTERNAL_ERROR;}
        if(result==SUNWARD_OK)++out.executed;
        else if(result==SUNWARD_NOT_READY || result==SUNWARD_UNSUPPORTED || result==SUNWARD_INVALID_ARGUMENT)
            ++out.rejected;
        else ++out.failed;
    }
    return SUNWARD_OK;
}
}

extern "C" int32_t __cdecl SunwardHookArmGameplayCommands(const SunwardGameplayCommandAdmissionV1* info){
    using namespace sunward::host;
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    const auto thread=owner.load(std::memory_order_acquire);
    if(!thread)return SUNWARD_NOT_READY;
    if(thread!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    try{return gameplay_commands::arm(info);}catch(...){return SUNWARD_INTERNAL_ERROR;}
}
extern "C" int32_t __cdecl SunwardHookDrainGameplayCommands(SunwardRuntimeGameplayExecuteFn execute,
    void* context,SunwardGameplayDrainV1* out,uint32_t size){
    using namespace sunward::host;
    if(!out || size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    *out={};
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    const auto thread=owner.load(std::memory_order_acquire);
    if(!thread)return SUNWARD_NOT_READY;
    if(thread!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    try{return gameplay_commands::drain(execute,context,*out);}catch(...){gameplay_commands::reset();return SUNWARD_INTERNAL_ERROR;}
}
