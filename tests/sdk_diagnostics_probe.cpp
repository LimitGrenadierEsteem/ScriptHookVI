#include <sunward/sdk/sdk.h>
#include <iostream>
#include <cstring>
#include <cwchar>
using namespace sunward::sdk;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
namespace {
uint32_t mode=0,module_calls=0,discovered=2;
int32_t __cdecl stats(SunwardHookStatsV1* out,uint32_t capacity){
    if(mode==9)return SUNWARD_BUSY;
    SunwardHookStatsV4 data{};
    auto& v3=data.v3;
    v3.v2.v1.abi=SUNWARD_SCRIPT_ABI;
    v3.v2.v1.discovered=discovered;v3.v2.v1.loaded=1;
    v3.session_flags=SUNWARD_SESSION_ACTIVE|SUNWARD_SESSION_FRAME_OBSERVED|
        SUNWARD_SESSION_INPUT_OBSERVED|SUNWARD_SESSION_INPUT_AVAILABLE;
    v3.last_tick_age_ms=10;v3.last_input_age_ms=20;
    data.input.size=sizeof(data.input);data.input.version=1;
    data.input.flags=SUNWARD_INPUT_HEALTH_PUBLISHED|SUNWARD_INPUT_HEALTH_AVAILABLE|SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED;
    data.input.source_observed_age_ms=3000;
    uint32_t size=capacity;
    if(size>sizeof(data))return SUNWARD_INVALID_ARGUMENT;
    if(mode==1&&size>sizeof(v3))size=sizeof(v3);
    if(mode==2&&size>sizeof(v3.v2.v1))size=sizeof(v3.v2.v1);
    v3.v2.v1.size=size;
    std::memcpy(out,&data,size);
    return SUNWARD_OK;
}
int32_t __cdecl module(uint32_t index,SunwardModuleDiagnosticsV1* out,uint32_t capacity){
    ++module_calls;
    if(capacity<sizeof(*out)||index>=discovered)return SUNWARD_INVALID_ARGUMENT;
    if(mode==3&&index==1)return SUNWARD_BUSY;
    if(mode==4&&index==1)return SUNWARD_INVALID_ARGUMENT;
    *out={};out->size=sizeof(*out);out->version=1;out->module_count=discovered;
    out->generation=(mode==5&&index==1)?8:7;
    out->info.v1.size=sizeof(out->info);
    out->info.v1.state=SUNWARD_MODULE_ACTIVE;
    wcscpy_s(out->info.v1.name,index?L"second.asi":L"first.asi");
    if(mode==6)++out->module_count;
    if(mode==7)std::fill(std::begin(out->info.v1.name),std::end(out->info.v1.name),L'x');
    if(mode==8)out->info.v1.size=4;
    return SUNWARD_OK;
}
}
int main(){
    Diagnostics absent{Host{}};
    CHECK(absent.session().code==SUNWARD_NOT_READY);
    CHECK(absent.modules().code==SUNWARD_NOT_READY);
    SunwardScriptHostV1 api{};api.size=sizeof(api);api.abi=SUNWARD_SCRIPT_ABI;
    api.get_stats=stats;api.get_module_diagnostics=module;
    api.capabilities=SUNWARD_CAP_MODULE_DIAGNOSTICS;
    Diagnostics read{Host(&api)};
    api.get_stats=nullptr;api.get_module_diagnostics=nullptr;api.capabilities=0;
    CHECK(read.status()==SUNWARD_OK);
    auto session=read.session();
    CHECK(session&&session.value.active()&&session.value.has_input_health);
    CHECK(session.value.frame_state()==HealthState::live);
    CHECK(session.value.frame_state(9)==HealthState::stale);
    CHECK(session.value.publication_state()==HealthState::live);
    CHECK(session.value.source_state()==HealthState::stale);
    CHECK(session.value.source_state(3000)==HealthState::live);
    auto state=session.value;
    state.stats.session_flags=SUNWARD_SESSION_ACTIVE;
    state.input.flags=0;
    CHECK(state.frame_state()==HealthState::waiting&&state.source_state()==HealthState::waiting);
    state.input.flags=SUNWARD_INPUT_HEALTH_PUBLISHED;
    CHECK(state.source_state()==HealthState::unavailable);
    state.input.flags|=SUNWARD_INPUT_HEALTH_AVAILABLE;
    CHECK(state.source_state()==HealthState::unknown);
    state.input.flags|=SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED;
    state.input.source_observed_age_ms=SUNWARD_SESSION_AGE_UNKNOWN;
    CHECK(state.source_state(UINT64_MAX)==HealthState::unknown);
    state.stats.session_flags=0;
    CHECK(state.source_state()==HealthState::inactive);
    mode=1;session=read.session();CHECK(session&&!session.value.has_input_health);
    CHECK(session.value.source_state()==HealthState::unknown);
    mode=2;CHECK(read.session().code==SUNWARD_UNSUPPORTED);
    mode=9;CHECK(read.session().code==SUNWARD_BUSY);
    mode=0;
    auto list=read.modules();CHECK(list&&list.value.records.size()==2);
    CHECK(list.value.generation==7&&!list.value.truncated&&list.value.counters.discovered==2);
    CHECK(std::wstring(list.value.records[0].info.v1.name)==L"first.asi");
    list=read.modules(1);CHECK(list&&list.value.truncated&&list.value.records.size()==1);
    for(uint32_t invalid:{3u,4u,5u,6u,7u,8u}){
        mode=invalid;list=read.modules();
        CHECK(!list&&list.value.records.empty()&&list.value.generation==0);
        CHECK(list.code==(invalid<=6?SUNWARD_BUSY:SUNWARD_UNSUPPORTED));
    }
    mode=0;discovered=0;const auto before=module_calls;
    list=read.modules();CHECK(list&&list.value.records.empty()&&module_calls==before);
    CHECK(read.modules(0).code==SUNWARD_INVALID_ARGUMENT);
    CHECK(read.modules(257).code==SUNWARD_INVALID_ARGUMENT);
    CHECK(Diagnostics(Host(&api)).modules().code==SUNWARD_UNSUPPORTED);
    std::cout<<"SDK diagnostics, freshness, owned callbacks and coherent bounded module lists PASS\n";
    return 0;
}
