#include "sunward_gameplay_runtime.h"
#include "sunward_gameplay_command_runtime.h"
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
    integration.flags=SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE;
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
    HMODULE fixture=LoadLibraryW(module.c_str());
    CHECK(fixture);
    using Result=uint32_t(__cdecl*)();
    auto result=reinterpret_cast<Result>(GetProcAddress(fixture,"SunwardGameplayFixtureResult"));
    const bool success=result && result()==0;
    FreeLibrary(fixture);
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    CHECK(success);
    CHECK(SunwardHookPublishGameplaySnapshot(&info,entities)==SUNWARD_NOT_READY);
    std::cout<<"Gameplay snapshots, handles, command admission, quotas and drain PASS\n";
    return 0;
}
