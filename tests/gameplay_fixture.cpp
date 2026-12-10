#include "sunward_gameplay.h"
#include "sunward_gameplay_commands.h"
namespace {
const SunwardScriptHostV1* host=nullptr;
uint32_t frames=0, failures=0;
SunwardEntityHandleV1 first{}, removed{}, resumed{};
SunwardEntityApiV1 entity{};
SunwardPlayerApiV1 player{};
SunwardWorldApiV1 world{};
SunwardGameplayCommandsApiV1 commands{};
uint64_t last_ticket=0;
void check(bool value) { if (!value) ++failures; }
}
extern "C" __declspec(dllexport) uint32_t __cdecl SunwardScriptAbi(){return SUNWARD_SCRIPT_ABI;}
extern "C" __declspec(dllexport) int32_t __cdecl SunwardScriptInit(const SunwardScriptHostV1* h){
    if (!h || !h->query_api) return SUNWARD_INVALID_ARGUMENT;
    host=h; frames=failures=0; return SUNWARD_OK;
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptTick(double){
    ++frames;
    auto* ctx=host->module_context;
    if (frames==3) {
        SunwardEntityApiV1 unused{};
        check(host->query_api(ctx,SUNWARD_ENTITY_API_NAME,1,0,&unused,sizeof(unused))==SUNWARD_NOT_READY);
        SunwardEntitySnapshotV1 value{};
        check(entity.read && entity.read(ctx,first,&value,sizeof(value))==SUNWARD_NOT_READY);
        return;
    }
    const auto a=host->query_api(ctx,SUNWARD_ENTITY_API_NAME,1,0,&entity,sizeof(entity));
    const auto b=host->query_api(ctx,SUNWARD_PLAYER_API_NAME,1,0,&player,sizeof(player));
    const auto c=host->query_api(ctx,SUNWARD_WORLD_API_NAME,1,0,&world,sizeof(world));
    check(a==SUNWARD_OK && b==SUNWARD_OK && c==SUNWARD_OK);
    if(a!=SUNWARD_OK||b!=SUNWARD_OK||c!=SUNWARD_OK)return;
    SunwardEntitySnapshotV1 value{};
    SunwardWorldSnapshotV1 state{};
    check(player.read_local(ctx,&value,sizeof(value))==SUNWARD_OK);
    check(world.read(ctx,&state,sizeof(state))==SUNWARD_OK);
    check(state.frame==frames && state.generation==value.handle.generation);
    check(state.entity_count==(frames==1?2u:1u));
    if(frames==1){
        first=value.handle;
        SunwardEntitySnapshotV1 second{};
        check(world.entity_at(ctx,1,&second,sizeof(second))==SUNWARD_OK);
        removed=second.handle;
        check(first.id && removed.id && first.id!=removed.id);
    }else if(frames==2){
        check(value.handle.id==first.id && value.handle.generation==first.generation && value.x==2.0);
        SunwardEntitySnapshotV1 dead{};
        check(entity.read(ctx,removed,&dead,sizeof(dead))==SUNWARD_NOT_READY);
    }else if(frames==4){
        check(value.handle.generation!=first.generation);
        resumed=value.handle;
        SunwardEntitySnapshotV1 dead{};
        check(entity.read(ctx,first,&dead,sizeof(dead))==SUNWARD_NOT_READY);
    }else if(frames==5){
        check(value.handle.generation!=resumed.generation);
        SunwardEntitySnapshotV1 dead{};
        check(entity.read(ctx,resumed,&dead,sizeof(dead))==SUNWARD_NOT_READY);
    }
    SunwardEntitySnapshotV1 resolved{};
    check(entity.read(ctx,value.handle,&resolved,sizeof(resolved))==SUNWARD_OK);
    check(resolved.x==value.x);
    SunwardGameplayCommandV1 request{sizeof(request),1,SUNWARD_GAMEPLAY_COMMAND_SET_POSITION,0,value.handle,4.0,5.0,6.0};
    uint64_t ticket=0;
    const auto command_status=host->query_api(ctx,SUNWARD_GAMEPLAY_COMMANDS_API_NAME,1,0,&commands,sizeof(commands));
    if(frames==5){
        check(command_status==SUNWARD_NOT_READY);
        check(commands.submit && commands.submit(ctx,&request,&ticket)==SUNWARD_NOT_READY);
        return;
    }
    check(command_status==SUNWARD_OK);
    if(command_status!=SUNWARD_OK)return;
    auto bad=request;bad.target.generation=0;
    check(commands.submit(ctx,&bad,&ticket)==SUNWARD_NOT_READY && ticket==0);
    bad=request;bad.kind=SUNWARD_GAMEPLAY_COMMAND_SET_VELOCITY;
    check(commands.submit(ctx,&bad,&ticket)==SUNWARD_UNSUPPORTED && ticket==0);
    bad=request;bad.reserved=1;
    check(commands.submit(ctx,&bad,&ticket)==SUNWARD_INVALID_ARGUMENT && ticket==0);
    const uint32_t limit=frames==1?SUNWARD_GAMEPLAY_COMMANDS_PER_MODULE:1;
    for(uint32_t i=0;i<limit;++i){
        check(commands.submit(ctx,&request,&ticket)==SUNWARD_OK);
        check(ticket>last_ticket);
        last_ticket=ticket;
    }
    if(frames==1)check(commands.submit(ctx,&request,&ticket)==SUNWARD_BUSY && ticket==0);
}
extern "C" __declspec(dllexport) void __cdecl SunwardScriptShutdown(){host=nullptr;}
extern "C" __declspec(dllexport) uint32_t __cdecl SunwardGameplayFixtureResult(){return frames==5?failures:999u;}
