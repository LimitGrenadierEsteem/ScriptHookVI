#include "manifest.h"
#include "sunward_script_hook.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs=std::filesystem;
namespace {
constexpr const char* private_value="DO_NOT_LOG_PRIVATE_VALUE_7cc9";
unsigned starts=0,stops=0;
bool running=false;
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int32_t __cdecl monitor_control(uint32_t enabled){
    if(enabled==1)++starts;
    else if(enabled==0)++stops;
    else return SUNWARD_INVALID_ARGUMENT;
    return SUNWARD_OK;
}
void write(const fs::path& path,const std::string& value){
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out<<value;out.close();check(bool(out),"write fixture");
}
std::string read(const fs::path& path){
    std::ifstream in(path,std::ios::binary);
    check(bool(in),"open diagnostic log");
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
fs::path sidecar(const fs::path& module){auto result=module;result+=L".json";return result;}
struct Fixture {
    fs::path root;
    Fixture(){
        root=fs::temp_directory_path()/(L"sunward-manifest-diagnostics-"
            +std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        check(fs::create_directory(root),"create temporary root");
    }
    ~Fixture(){
        if(running)SunwardHookShutdown();
        SunwardHookConfigureMonitor(nullptr);
        std::error_code ec;fs::remove_all(root,ec);
    }
};
void contains(const std::string& text,std::initializer_list<std::string> expected){
    for(const auto& part:expected)
        if(text.find(part)==std::string::npos)
            throw std::runtime_error("missing diagnostic: "+part+" in "+text);
}
std::string expect_error(const fs::path& directory,const std::vector<fs::path>& modules,
    std::initializer_list<std::string> expected){
    try { (void)sunward::plan_scripts(directory,modules); }
    catch(const std::exception& error){
        const std::string text=error.what();
        contains(text,expected);
        check(text.size()<1024,"diagnostic is bounded");
        check(text.find_first_of("\r\n")==std::string::npos,"diagnostic has one line");
        check(text.find(private_value)==std::string::npos,"private JSON values omitted");
        check(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),
            static_cast<int>(text.size()),nullptr,0)>0,"diagnostic is valid UTF-8");
        return text;
    }
    throw std::runtime_error("invalid sidecar unexpectedly accepted");
}
}

int wmain(int argc,wchar_t** argv){
    try {
        check(argc==2,"expected performance-monitor fixture path");
        Fixture fixture;
        const auto plan_root=fixture.root/L"plan";
        check(fs::create_directory(plan_root),"create parser root");
        const auto consumer=plan_root/L"a_consumer.asi";
        const auto provider=plan_root/L"z_provider.asi";
        const std::vector<fs::path> modules{consumer,provider};
        const std::string good_provider=R"({"schema":2,"id":"provider","version":"2.3.4"})";
        write(sidecar(provider),good_provider);

        const std::string malformed=std::string(R"({"schema":2,"id":"consumer","version":"1.0.0","private":")")
            +private_value+R"(" trailing})";
        write(sidecar(consumer),malformed);
        expect_error(plan_root,modules,{"a_consumer.asi.json","invalid JSON at byte "});

        write(sidecar(consumer),std::string(R"({"schema":2,"id":"consumer","version":"1.0.0","id":")")+private_value+R"("})");
        expect_error(plan_root,modules,{"a_consumer.asi.json","duplicate sidecar key"});

        write(sidecar(consumer),R"({"schema":2,"id":"consumer"})");
        expect_error(plan_root,modules,{"a_consumer.asi.json","missing required field 'version'"});

        write(sidecar(consumer),std::string(R"({"schema":2,"id":{"private":")")+private_value+R"("},"version":"1.0.0"})");
        expect_error(plan_root,modules,{"a_consumer.asi.json","field 'id' must be a string"});

        write(sidecar(consumer),R"({"schema":2,"id":"consumer","version":"1.0.0","depends":[{"id":"missing","major":1,"min_minor":0}]})");
        expect_error(plan_root,modules,{"a_consumer.asi.json","unknown ASI dependency 'missing'"});

        write(sidecar(consumer),R"({"schema":2,"id":"consumer","version":"1.0.0","depends":[{"id":"provider","major":1,"min_minor":5}]})");
        expect_error(plan_root,modules,{"a_consumer.asi.json","dependency version incompatible",
            "requires major 1","minimum minor 5","found version '2.3.4'"});

        write(sidecar(consumer),R"({"schema":2,"id":"provider","version":"1.0.0"})");
        expect_error(plan_root,modules,{"a_consumer.asi.json","z_provider.asi.json","duplicate module id 'provider'"});

        write(sidecar(consumer),R"({"schema":1,"id":"consumer","version":"1.0.0","depends":["provider"]})");
        write(sidecar(provider),R"({"schema":1,"id":"provider","version":"2.3.4","depends":["consumer"]})");
        expect_error(plan_root,modules,{"a_consumer.asi.json","cyclic ASI dependency involving 'consumer'"});

        const auto unicode=plan_root/(std::wstring(110,L'\u0436')+L".asi");
        write(sidecar(unicode),malformed);
        expect_error(plan_root,{unicode},{"sidecar '","...","invalid JSON at byte "});

        // A genuine module can observe any Init callback. Invalid metadata must
        // reject the full plan before this first, alphabetically earlier ASI runs.
        const auto runtime_root=fixture.root/L"runtime";
        const auto scripts=runtime_root/L"scripts";
        check(fs::create_directories(scripts),"create runtime scripts directory");
        const auto monitor=scripts/L"a_monitor.asi";
        const auto broken=scripts/L"z_broken.asi";
        fs::copy_file(fs::path(argv[1]),monitor);
        write(broken,"not loaded because its sidecar fails preflight");
        write(sidecar(broken),malformed);
        check(SunwardHookConfigureMonitor(monitor_control)==SUNWARD_OK,"configure callback witness");
        check(SunwardHookInitialize(runtime_root.c_str())==SUNWARD_INTERNAL_ERROR,"reject invalid startup plan");
        check(starts==0&&stops==0&&SunwardHookLoadedCount()==0,"no native Init before valid plan");
        check(SunwardHookTick(0.0)==SUNWARD_NOT_READY,"failed initialization leaves no owner");
        const auto log=read(runtime_root/L"ScriptHookVI.log");
        contains(log,{"Script Hook initialization failed:","z_broken.asi.json","invalid JSON at byte "});
        check(log.find(private_value)==std::string::npos,"log omits private JSON payload");

        write(sidecar(broken),R"({"schema":2,"id":"broken","version":"1.0.0","enabled":false})");
        check(SunwardHookInitialize(runtime_root.c_str())==SUNWARD_OK,"recover after repairing metadata");
        running=true;
        check(starts==1&&stops==0&&SunwardHookLoadedCount()==1,"recovery initializes module exactly once");
        check(SunwardHookShutdown()==SUNWARD_OK,"successful shutdown after recovery");
        running=false;
        check(starts==1&&stops==1,"recovery pairs init and shutdown");
        std::cout<<"Manifest diagnostics, UTF-8/privacy bounds, preflight isolation and recovery PASS\n";
        return 0;
    }catch(const std::exception& error){
        std::cerr<<"FAIL: "<<error.what()<<'\n';
        return 1;
    }
}
