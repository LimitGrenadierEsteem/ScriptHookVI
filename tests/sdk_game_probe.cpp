#include <sunward/sdk/sdk.h>
#include <iostream>
using namespace sunward::sdk;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
int main(){
    SunwardScriptHostV1 api{};api.size=sizeof(api);api.abi=SUNWARD_SCRIPT_ABI;
    Game game{Host(&api)};
    SunwardFrameContextV1 frame{};frame.size=42;
    CHECK(game.frame(frame)==SUNWARD_UNSUPPORTED&&frame.size==0);
    SunwardInputHealthV1 input{};input.size=42;
    CHECK(game.input_health(input)==SUNWARD_UNSUPPORTED&&input.size==0);
    SunwardGameIntegrationV1 report{};report.size=sizeof(report);report.version=1;
    report.flags=SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE;
    report.features=SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK|SUNWARD_GAME_FEATURE_NATIVE_FRONTEND|SUNWARD_GAME_FEATURE_PC_MEMORY;
    const auto check=[&](uint64_t bit,const wchar_t* expected,const SunwardGameIntegrationV1* r,const SunwardHookStatsV3* s=nullptr){
        for(const auto& feature:game_features)
            if(feature.bit==bit)return std::wstring(evidence_text(feature,r,s))==expected;
        return false;
    };
    CHECK(check(SUNWARD_GAME_FEATURE_PC_MEMORY,L"UNKNOWN",nullptr));
    CHECK(check(SUNWARD_GAME_FEATURE_PC_MEMORY,L"IMPORT BOUND",&report));
    CHECK(check(SUNWARD_GAME_FEATURE_NATIVE_FRONTEND,L"ADAPTER INSTALLED",&report));
    CHECK(check(SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK,L"OBSERVED (runtime report)",&report));
    CHECK(check(SUNWARD_GAME_FEATURE_INPUT_SNAPSHOT,L"NOT REPORTED",&report));
    SunwardHookStatsV3 stats{};stats.session_flags=SUNWARD_SESSION_ACTIVE|SUNWARD_SESSION_INPUT_OBSERVED;
    CHECK(check(SUNWARD_GAME_FEATURE_INPUT_SNAPSHOT,L"OBSERVED (snapshot publication)",&report,&stats));
    std::cout<<"Game SDK evidence classification and optional frame negotiation PASS\n";return 0;
}
