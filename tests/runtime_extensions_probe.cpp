#include "sunward_script_hook.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
namespace fs=std::filesystem;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
int wmain(int argc,wchar_t** argv){
    CHECK(argc==2);
    const auto root=fs::temp_directory_path()/(L"sunward-runtime-events-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));fs::create_directory(root/L"scripts");
    struct Cleanup{fs::path p;~Cleanup(){std::error_code e;fs::remove_all(p,e);}}cleanup{root};
    fs::copy_file(argv[1],root/L"scripts"/L"fixture.asi");
    auto logs=[&]{std::ifstream f(root/L"ScriptHookVI.log");std::ostringstream s;s<<f.rdbuf();return s.str();};
    auto occurrences=[](const std::string& value,const std::string& part){
        size_t count=0,pos=0;
        while((pos=value.find(part,pos))!=std::string::npos){++count;pos+=part.size();}
        return count;
    };
    // Logging is asynchronous. A later FRAME_END record is the FIFO
    // barrier for all events generated earlier in that accepted Tick.
    auto wait_log_count=[&](const std::string& part,size_t expected){
        for(int i=0;i<200;++i){
            const auto count=occurrences(logs(),part);
            if(count>=expected)return count==expected;
            Sleep(5);
        }
        std::cerr<<logs()<<"\n";return false;
    };
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_OK);
    CHECK(SunwardHookLoadedCount()==1);
    auto console=FindWindowW(L"SunwardDeveloperConsoleV1",nullptr);
    CHECK(console);
    HWND input=nullptr,output=nullptr,child=nullptr;
    while((child=FindWindowExW(console,child,L"EDIT",nullptr))){
        if(GetWindowLongPtrW(child,GWL_STYLE)&ES_READONLY)output=child;else input=child;
    }
    CHECK(input&&output);
    auto run=[&](const wchar_t* line){
        SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(line));
        SendMessageW(console,WM_APP+1,0,0);
    };
    auto transcript=[&]{wchar_t text[16384]{};SendMessageW(output,WM_GETTEXT,16384,reinterpret_cast<LPARAM>(text));return std::wstring(text);};
    auto wait_for=[&](const wchar_t* text){
        for(int i=0;i<100;++i){if(transcript().find(text)!=std::wstring::npos)return true;Sleep(10);}
        return false;
    };
    run(L"help");CHECK(wait_for(L"fixture.echo - Echo a line"));
    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"fixture.e"));
    SendMessageW(input,EM_SETSEL,9,9);
    SendMessageW(console,WM_APP+2,VK_TAB,0);
    wchar_t current[513]{};SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"fixture.echo");
    run(L"FIXTURE.ECHO Hello SDK");
    CHECK(wait_for(L"Queued for next Hook Tick."));
    CHECK(transcript().find(L"fixture.echo: OK | Hello SDK")==std::wstring::npos);
    CHECK(logs().find("fixture event: started")==std::string::npos);
    SunwardInputSnapshotV1 snapshot{};snapshot.size=sizeof(snapshot);snapshot.version=1;snapshot.available=1;
    snapshot.timestamp_us=10;snapshot.connected_pads=1;
    snapshot.pads[0].buttons=SUNWARD_PAD_A;
    snapshot.pads[1].buttons=SUNWARD_PAD_B; // unused producer tail must be cleared
    snapshot.keys[1].virtual_key=0x5A;
    CHECK(SunwardHookPublishInput(&snapshot)==SUNWARD_OK);
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(wait_for(L"fixture.echo: OK | Hello SDK"));
    CHECK(wait_log_count("fixture event: end frame",1));
    auto text=logs();CHECK(text.find("fixture event: started")!=std::string::npos);
    CHECK(text.find("fixture event: input available")!=std::string::npos);
    CHECK(text.find("fixture event: frame")!=std::string::npos);
    CHECK(text.find("fixture event: new sample")<text.find("fixture event: frame"));
    CHECK(text.find("fixture event: frame")<text.find("fixture event: end frame"));
    SunwardHookStatsV4 stats{};
    CHECK(SunwardHookGetStats(&stats.v3.v2.v1,sizeof(stats))==SUNWARD_OK);
    CHECK(stats.v3.v2.v1.size==sizeof(stats)&&stats.input.source_samples==1);
    CHECK(stats.input.publications==1&&stats.input.source_timestamp_us==10);
    CHECK(SunwardHookPublishInput(&snapshot)==SUNWARD_OK);
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(wait_log_count("fixture event: end frame",2));
    CHECK(occurrences(logs(),"fixture event: new sample")==1);
    snapshot.timestamp_us=11;
    CHECK(SunwardHookPublishInput(&snapshot)==SUNWARD_OK);
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(wait_log_count("fixture event: end frame",3));
    CHECK(occurrences(logs(),"fixture event: new sample")==2);
    CHECK(SunwardHookGetStats(&stats.v3.v2.v1,sizeof(stats))==SUNWARD_OK);
    CHECK(stats.input.source_samples==2&&stats.input.publications==3);
    CHECK(stats.input.connected_pads==1&&stats.input.key_count==0);
    run(L"input");CHECK(wait_for(L"GameInput sample observations: 2 | Hook publications: 3"));
    snapshot.available=0;CHECK(SunwardHookPublishInput(&snapshot)==SUNWARD_OK);
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(wait_log_count("fixture event: end frame",4));
    CHECK(logs().find("fixture event: input unavailable")!=std::string::npos);
    CHECK(SunwardHookGetStats(&stats.v3.v2.v1,sizeof(stats))==SUNWARD_OK);
    CHECK(stats.input.source_samples==2&&stats.input.publications==4);
    CHECK(stats.input.flags==SUNWARD_INPUT_HEALTH_PUBLISHED);
    CHECK(stats.input.source_observed_age_ms==SUNWARD_SESSION_AGE_UNKNOWN);
    CHECK(stats.input.connected_pads==0);
    // Producer reappearing with the same timestamp establishes a new baseline.
    snapshot.available=1;
    CHECK(SunwardHookPublishInput(&snapshot)==SUNWARD_OK);
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(wait_log_count("fixture event: end frame",5));
    if(occurrences(logs(),"fixture event: new sample")!=3){
        std::cerr<<logs()<<"\n";
        SunwardHookStatsV4 detail{};
        SunwardHookGetStats(&detail.v3.v2.v1,sizeof(detail));
        std::cerr<<"Input observations: "<<detail.input.source_samples<<" publications: "<<detail.input.publications<<" flags: "<<detail.input.flags<<"\n";
    }
    CHECK(occurrences(logs(),"fixture event: new sample")==3);
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    CHECK(SunwardHookGetStats(&stats.v3.v2.v1,sizeof(stats))==SUNWARD_OK);
    CHECK(stats.input.flags==0&&stats.input.source_samples==0);
    CHECK(logs().find("fixture event: stopping")!=std::string::npos);
    // New lifecycle: no stale registrations, queue or replies.
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_OK);
    console=FindWindowW(L"SunwardDeveloperConsoleV1",nullptr);CHECK(console);
    input=nullptr;output=nullptr;child=nullptr;
    while((child=FindWindowExW(console,child,L"EDIT",nullptr))){
        if(GetWindowLongPtrW(child,GWL_STYLE)&ES_READONLY)output=child;else input=child;
    }
    CHECK(input&&output);
    run(L"fixture.fail");run(L"fixture.echo must cancel");
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(wait_for(L"fixture.fail: INTERNAL_ERROR"));
    CHECK(wait_for(L"fixture.echo: cancelled"));
    SunwardModuleInfoV1 record{};
    CHECK(SunwardHookGetModuleInfo(0,&record,sizeof(record))==SUNWARD_OK);
    CHECK(record.state==SUNWARD_MODULE_TICK_DISABLED);
    run(L"fixture.echo after fault");CHECK(wait_for(L"Unknown command. Type help."));
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    std::cout<<"Runtime event observations, custom console queue, owner thread and revocation PASS\n";
    return 0;
}
