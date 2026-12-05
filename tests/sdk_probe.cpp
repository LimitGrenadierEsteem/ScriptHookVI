#include "sunward_script_hook.h"
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
namespace fs=std::filesystem;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL " #x "\n";return 1;}}while(0)
int wmain(int argc,wchar_t** argv){
    CHECK(argc==3);
    auto root=fs::temp_directory_path()/(L"sunward-sdk-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));struct Cleanup{fs::path p;~Cleanup(){std::error_code e;fs::remove_all(p,e);}}cleanup{root};
    CHECK(SunwardHookVersion()==SUNWARD_HOOK_VERSION);
    CHECK(SunwardHookInitialize(root.c_str())==0);
    std::atomic<int32_t> wrong_thread{SUNWARD_OK};
    std::thread foreign([&]{wrong_thread.store(SunwardHookTick(0.01),std::memory_order_release);});
    foreign.join();
    CHECK(wrong_thread.load(std::memory_order_acquire)==SUNWARD_WRONG_THREAD);
    CHECK(SunwardHookTick(-0.01)==SUNWARD_INVALID_ARGUMENT);
    CHECK(SunwardHookTick(std::numeric_limits<double>::quiet_NaN())==SUNWARD_INVALID_ARGUMENT);
    SunwardHookStatsV1 s{};
    CHECK(SunwardHookGetStats(nullptr,sizeof(s))==SUNWARD_INVALID_ARGUMENT);
    CHECK(SunwardHookGetStats(&s,1)==SUNWARD_INVALID_ARGUMENT);
    CHECK(SunwardHookTick(0.01)==0);
    CHECK(SunwardHookGetStats(&s,sizeof(s))==0 && s.ticks==1 && s.callbacks==0);
    CHECK(SunwardHookShutdown()==0);
    fs::copy_file(argv[1],root/L"scripts"/L"tick.asi");
    {std::ofstream f(root/L"scripts"/L"bad.asi");f<<"not a DLL";}
    CHECK(SunwardHookInitialize(root.c_str())==0);
    CHECK(SunwardHookGetStats(&s,sizeof(s))==0 && s.discovered==2 && s.loaded==1 && s.rejected==1 && s.tick_active==1);
    SunwardModuleInfoV1 r{};
    CHECK(SunwardHookGetModuleInfo(0,&r,sizeof(r))==0 && r.state==SUNWARD_MODULE_LOAD_FAILED && r.win32_error!=0);
    CHECK(SunwardHookGetModuleInfo(1,&r,sizeof(r))==0 && r.state==SUNWARD_MODULE_ACTIVE);
    CHECK(SunwardHookGetModuleInfo(2,&r,sizeof(r))==SUNWARD_INVALID_ARGUMENT);
    SunwardModuleDiagnosticsV1 sample{};
    CHECK(SunwardHookGetModuleDiagnostics(0,&sample,sizeof(sample))==SUNWARD_OK);
    CHECK(sample.version==1 && sample.module_count==2 && sample.info.v1.state==SUNWARD_MODULE_LOAD_FAILED);
    CHECK(SunwardHookGetModuleDiagnostics(1,&sample,sizeof(sample))==SUNWARD_OK);
    CHECK(sample.info.v1.state==SUNWARD_MODULE_ACTIVE);
    CHECK(SunwardHookGetModuleDiagnostics(2,&sample,sizeof(sample))==SUNWARD_INVALID_ARGUMENT && sample.size==0);
    CHECK(SunwardHookGetModuleDiagnostics(0,&sample,sizeof(sample)-1)==SUNWARD_INVALID_ARGUMENT);
    std::atomic<bool> worker_read{false};
    std::thread observer([&]{
        SunwardModuleDiagnosticsV1 copy{};
        worker_read.store(SunwardHookGetModuleDiagnostics(1,&copy,sizeof(copy))==SUNWARD_OK
            &&copy.info.v1.state==SUNWARD_MODULE_ACTIVE);
    });
    observer.join();CHECK(worker_read.load());
    CHECK(SunwardHookTick(0.01)==0);
    CHECK(SunwardHookTick(0.01)==0);
    CHECK(SunwardHookTick(0.01)==0);
    CHECK(SunwardHookGetStats(&s,sizeof(s))==0 && s.ticks==3 && s.callbacks==2 && s.callback_errors==1 && s.tick_active==0);
    CHECK(SunwardHookGetModuleInfo(1,&r,sizeof(r))==0 && r.state==SUNWARD_MODULE_TICK_DISABLED && r.ticks==2);
    CHECK(SunwardHookShutdown()==0);
    CHECK(SunwardHookGetModuleInfo(1,&r,sizeof(r))==0 && r.state==SUNWARD_MODULE_UNLOADED);
    CHECK(SunwardHookGetModuleDiagnostics(1,&sample,sizeof(sample))==SUNWARD_OK);
    CHECK(sample.info.v1.state==SUNWARD_MODULE_UNLOADED&&sample.info.v1.ticks==2);
    fs::remove(root/L"scripts"/L"tick.asi");fs::remove(root/L"scripts"/L"bad.asi");
    fs::copy_file(argv[2],root/L"scripts"/L"quarantine.asi");
    CHECK(SunwardHookInitialize(root.c_str())==0);
    CHECK(SunwardHookShutdown()==SUNWARD_INTERNAL_ERROR);
    CHECK(SunwardHookGetStats(&s,sizeof(s))==0 && s.quarantined==1 && s.loaded==0);
    CHECK(SunwardHookGetModuleInfo(0,&r,sizeof(r))==0 && r.state==SUNWARD_MODULE_QUARANTINED);
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_BUSY);
    CHECK(GetModuleHandleW(L"quarantine.asi")!=nullptr);
    std::cout<<"SDK diagnostics, rejected modules, tick compaction and quarantine PASS\n";
    return 0;
}
