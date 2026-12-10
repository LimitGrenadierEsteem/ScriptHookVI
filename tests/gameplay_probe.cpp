#include "sunward_gameplay_runtime.h"
#include "sunward_gameplay_command_runtime.h"
#include "sunward_native_adapter.h"
#include <thread>
#include <windows.h>
#include <filesystem>
#include <cstring>
#include <iostream>
#include <string>
namespace fs=std::filesystem;
#define CHECK(x) do { if(!(x)){std::cerr<<"FAIL: "<<#x<<"\n";return 1;} } while(0)
namespace {
struct Consumer { uint32_t calls=0;uint64_t last_ticket=0;bool reject=false;bool valid=true; };
int32_t __cdecl execute(void* context,const SunwardRuntimeGameplayCommandV1* cmd){
    auto& consumer=*static_cast<Consumer*>(context);
    ++consumer.calls;
    if(!cmd || cmd->size!=sizeof(*cmd) || cmd->version!=1 || cmd->kind!=SUNWARD_GAMEPLAY_COMMAND_SET_POSITION ||
        cmd->lifetime_id!=10 || cmd->world_generation!=1 || cmd->ticket<=consumer.last_ticket ||
        cmd->x!=4.0 || cmd->y!=5.0 || cmd->z!=6.0){consumer.valid=false;return SUNWARD_INTERNAL_ERROR;}
    consumer.last_ticket=cmd->ticket;
    return consumer.reject?SUNWARD_NOT_READY:SUNWARD_OK;
}
}
int wmain(int argc,wchar_t** argv){
    CHECK(argc==2);
    const auto root=fs::temp_directory_path()/(L"sunward-gameplay-"+std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(root/L"scripts");
    struct Cleanup{fs::path p;~Cleanup(){std::error_code ec;fs::remove_all(p,ec);}} cleanup{root};
    const auto module=root/L"scripts"/L"gameplay.asi";
    fs::copy_file(argv[1],module,fs::copy_options::overwrite_existing);
    SunwardGameIntegrationV1 integration{};
    integration.size=sizeof(integration);integration.version=SUNWARD_GAME_INTEGRATION_VERSION;
    integration.flags=SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE|SUNWARD_GAME_INTEGRATION_SYNTHETIC_FIXTURE;
    integration.machine=SUNWARD_GAME_MACHINE_X64;
    integration.features=SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK;
    integration.image_base=0x140000000ull;integration.image_size=0x10000;integration.entry_rva=0x1000;
    std::memset(integration.build_blake3,'a',64);
    CHECK(SunwardHookConfigureGameIntegration(&integration)==SUNWARD_OK);
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_OK);
    CHECK(SunwardHookLoadedCount()==1);
    SunwardGameplayPublicationV1 info{};
    info.size=sizeof(info);info.version=1;info.entity_count=2;
    info.world_generation=1;info.player_lifetime_id=10;
    std::memcpy(info.build_blake3,integration.build_blake3,65);
    SunwardRuntimeEntityV1 entities[2]={{10,1,0,1.0,0.0,0.0},{20,2,0,0.0,1.0,0.0}};
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_NOT_READY);
    SunwardNativeAdapterV1 adapter{}, status{};
    CHECK(SunwardHookGetNativeAdapter(&status,sizeof(status))==SUNWARD_NOT_READY);
    SunwardNativeAdapterStatusV1 profile{};
    CHECK(SunwardHookGetNativeAdapterStatus(&profile,sizeof(profile))==SUNWARD_OK);
    CHECK(profile.profile_state==SUNWARD_ADAPTER_PROFILE_UNKNOWN && profile.registered_source==0);
    CHECK(profile.missing_read_evidence==SUNWARD_ADAPTER_READ_EVIDENCE);
    adapter.size=sizeof(adapter);adapter.version=1;adapter.revision=1;
    adapter.source=SUNWARD_ADAPTER_SOURCE_SYNTHETIC;
    adapter.evidence=SUNWARD_ADAPTER_WRITE_EVIDENCE;
    adapter.supported_commands=SUNWARD_GAMEPLAY_COMMAND_MASK_POSITION;
    std::memcpy(adapter.build_blake3,integration.build_blake3,65);
    std::memset(adapter.evidence_sha256,'b',64);
    auto invalid=adapter;invalid.evidence=SUNWARD_ADAPTER_READ_EVIDENCE;
    CHECK(SunwardHookRegisterNativeAdapter(&invalid)==SUNWARD_NOT_READY);
    invalid=adapter;invalid.build_blake3[0]='c';
    CHECK(SunwardHookRegisterNativeAdapter(&invalid)==SUNWARD_UNSUPPORTED);
    invalid=adapter;invalid.evidence_sha256[64]='c';
    CHECK(SunwardHookRegisterNativeAdapter(&invalid)==SUNWARD_INVALID_ARGUMENT);
    int32_t other=SUNWARD_OK;
    std::thread worker([&]{other=SunwardHookRegisterNativeAdapter(&adapter);});worker.join();
    CHECK(other==SUNWARD_WRONG_THREAD);
    invalid=adapter;invalid.source=SUNWARD_ADAPTER_SOURCE_NATIVE;
    CHECK(SunwardHookRegisterNativeAdapter(&invalid)==SUNWARD_NOT_READY);
    CHECK(SunwardHookRegisterNativeAdapter(&adapter)==SUNWARD_OK);
    CHECK(SunwardHookRegisterNativeAdapter(&adapter)==SUNWARD_BUSY);
    CHECK(SunwardHookGetNativeAdapter(&status,sizeof(status))==SUNWARD_OK);
    CHECK(status.source==SUNWARD_ADAPTER_SOURCE_SYNTHETIC && status.revision==1);
    auto wrong=info;wrong.build_blake3[0]='b';
    CHECK(SunwardHookPublishGameplaySnapshot(&wrong,entities)==SUNWARD_UNSUPPORTED);
    auto duplicate=entities[1];entities[1].lifetime_id=10;
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_INVALID_ARGUMENT);
    entities[1]=duplicate;
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_OK);
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_BUSY);
    SunwardGameplayCommandAdmissionV1 admission{};
    admission.size=sizeof(admission);admission.version=1;
    admission.supported_mask=SUNWARD_GAMEPLAY_COMMAND_MASK_POSITION;
    admission.world_generation=1;
    std::memcpy(admission.build_blake3,integration.build_blake3,65);
    auto unsupported=admission;unsupported.supported_mask=SUNWARD_GAMEPLAY_COMMAND_MASK_VELOCITY;
    CHECK(SunwardHookArmGameplayCommands(&unsupported)==SUNWARD_NOT_READY);
    auto wrong_admission=admission;wrong_admission.world_generation=2;
    CHECK(SunwardHookArmGameplayCommands(&wrong_admission)==SUNWARD_NOT_READY);
    CHECK(SunwardHookArmGameplayCommands(&admission)==SUNWARD_OK);
    CHECK(SunwardHookArmGameplayCommands(&admission)==SUNWARD_BUSY);
    CHECK(SunwardHookTick(0.016)==SUNWARD_OK);
    SunwardGameplayDrainV1 drain{};
    Consumer consumer{};
    CHECK(SunwardHookDrainGameplayCommands(execute,&consumer,&drain,sizeof(drain))==SUNWARD_OK);
    CHECK(consumer.valid && consumer.calls==SUNWARD_GAMEPLAY_COMMANDS_PER_MODULE);
    CHECK(drain.executed==SUNWARD_GAMEPLAY_COMMANDS_PER_MODULE && !drain.rejected && !drain.failed);
    CHECK(SunwardHookDrainGameplayCommands(execute,&consumer,&drain,sizeof(drain))==SUNWARD_NOT_READY);
    info.entity_count=1;entities[0].x=2.0;
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_OK);
    CHECK(SunwardHookArmGameplayCommands(&admission)==SUNWARD_OK);
    CHECK(SunwardHookTick(0.016)==SUNWARD_OK);
    // An undrained batch must expire on the next Tick.
    CHECK(SunwardHookTick(0.016)==SUNWARD_OK);
    CHECK(SunwardHookDrainGameplayCommands(execute,&consumer,&drain,sizeof(drain))==SUNWARD_NOT_READY);
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_OK);
    CHECK(SunwardHookArmGameplayCommands(&admission)==SUNWARD_OK);
    CHECK(SunwardHookTick(0.016)==SUNWARD_OK);
    consumer.reject=true;
    CHECK(SunwardHookDrainGameplayCommands(execute,&consumer,&drain,sizeof(drain))==SUNWARD_OK);
    CHECK(consumer.valid && consumer.calls==SUNWARD_GAMEPLAY_COMMANDS_PER_MODULE+1);
    CHECK(!drain.executed && drain.rejected==1 && !drain.failed);
    info.world_generation=2;
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_OK);
    CHECK(SunwardHookTick(0.016)==SUNWARD_OK);
    SunwardGameplayLifecycleStatsV1 life{};
    CHECK(SunwardHookGetGameplayLifecycleStats(&life,sizeof(life))==SUNWARD_OK);
    CHECK(life.publications==4 && life.admitted==4 && life.retained==1 && life.retired==3);
    CHECK(life.discontinuities==2 && life.active_entities==1 && life.frame==5 && life.world_generation==2);
    HMODULE fixture=LoadLibraryW(module.c_str());
    CHECK(fixture);
    using Result=uint32_t(__cdecl*)();
    auto result=reinterpret_cast<Result>(GetProcAddress(fixture,"SunwardGameplayFixtureResult"));
    const bool success=result && result()==0;
    FreeLibrary(fixture);
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    CHECK(success);
    CHECK(SunwardHookGetNativeAdapter(&status,sizeof(status))==SUNWARD_NOT_READY);
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_NOT_READY);
    integration.flags=SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE;
    std::memcpy(integration.build_blake3,"b99f876b74d4a77f03af5f878223b27bd647b5c35a79d5decd9f716504239e93",65);
    std::memcpy(adapter.build_blake3,integration.build_blake3,65);
    CHECK(SunwardHookConfigureGameIntegration(&integration)==SUNWARD_OK);
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_OK);
    CHECK(SunwardHookGetNativeAdapterStatus(&profile,sizeof(profile))==SUNWARD_OK);
    CHECK(profile.profile_state==SUNWARD_ADAPTER_PROFILE_RESEARCH_ONLY && !profile.approved_evidence && !profile.approved_commands);
    CHECK(SunwardHookRegisterNativeAdapter(&adapter)==SUNWARD_NOT_READY);
    adapter.source=SUNWARD_ADAPTER_SOURCE_NATIVE;
    CHECK(SunwardHookRegisterNativeAdapter(&adapter)==SUNWARD_NOT_READY);
    CHECK(SunwardHookGetGameplayLifecycleStats(&life,sizeof(life))==SUNWARD_NOT_READY);
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_NOT_READY);
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    std::cout<<"Gameplay snapshots, handles, adapter gating, command admission, quotas and drain PASS\n";
    return 0;
}
