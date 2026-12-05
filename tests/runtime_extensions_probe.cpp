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
    CHECK(SunwardHookPublishInput(&snapshot)==SUNWARD_OK);
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(wait_for(L"fixture.echo: OK | Hello SDK"));
    auto text=logs();CHECK(text.find("fixture event: started")!=std::string::npos);
    CHECK(text.find("fixture event: input available")!=std::string::npos);
    CHECK(text.find("fixture event: frame")!=std::string::npos);
    snapshot.available=0;CHECK(SunwardHookPublishInput(&snapshot)==SUNWARD_OK);
    CHECK(SunwardHookTick(.016)==SUNWARD_OK);
    CHECK(logs().find("fixture event: input unavailable")!=std::string::npos);
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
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
