#include "host_internal.h"
namespace sunward::host {
Registry& registry() { static auto* r = new Registry; return *r; }
std::atomic<DWORD> owner{0};
std::atomic<bool> busy{false};
std::atomic<uint32_t> count{0}, discovered{0}, rejected{0}, tick_active{0}, quarantined{0};
Counter ticks{0}, callbacks{0}, callback_errors{0}, tick_total_us{0}, tick_max_us{0};
Counter tasks_queued{0}, tasks_executed{0}, task_errors{0}, services_called{0};
Counter session_started_ms{0}, completed_ticks{0}, last_tick_ms{0};
thread_local Module* current_module = nullptr;


bool ordinary_path(const fs::path& path,bool directory) {
    const auto flags=GetFileAttributesW(path.c_str());
    return flags!=INVALID_FILE_ATTRIBUTES && !(flags&FILE_ATTRIBUTE_REPARSE_POINT)
        && ((flags&FILE_ATTRIBUTE_DIRECTORY)!=0)==directory;
}
template<class T> T symbol(HMODULE m,const char* name){return reinterpret_cast<T>(GetProcAddress(m,name));}
void quarantine(Module& m,SunwardModuleInfoV1& r) {
    // An escaping callback may leave live worker threads. Keep its module and
    // host mapped until process exit; never execute its callbacks again.
    m.handle=nullptr;
    r.state=SUNWARD_MODULE_QUARANTINED;
    quarantined.fetch_add(1,std::memory_order_relaxed);
    log::record(r,L"quarantined until process exit");
}
void reset_stats(){
    for(auto* c:{&ticks,&callbacks,&callback_errors,&tick_total_us,&tick_max_us,&tasks_queued,&tasks_executed,&task_errors,&services_called})c->store(0,std::memory_order_relaxed);
    completed_ticks.store(0,std::memory_order_relaxed);
    last_tick_ms.store(0,std::memory_order_relaxed);
    session_started_ms.store(GetTickCount64(),std::memory_order_relaxed);
    discovered.store(0);rejected.store(0);tick_active.store(0);count.store(0);
}
void load_script(const fs::path& path,size_t index) {
    auto& reg=registry();
    auto& r=reg.records[index];
    auto began=Clock::now();
    auto entry=std::make_unique<Module>();
    entry->index=index;
    // Optional plug-ins must not block the game thread on a loader error dialog.
    // Scope the policy to this thread and retain the actual LoadLibrary error.
    DWORD previous_error_mode=0;
    const DWORD load_error_mode=GetThreadErrorMode()|SEM_FAILCRITICALERRORS|SEM_NOOPENFILEERRORBOX;
    const bool changed_error_mode=SetThreadErrorMode(load_error_mode,&previous_error_mode)!=FALSE;
    entry->handle=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    const DWORD load_error=entry->handle?ERROR_SUCCESS:GetLastError();
    if(changed_error_mode)SetThreadErrorMode(previous_error_mode,nullptr);
    if(!entry->handle){
        r.win32_error=load_error;r.state=SUNWARD_MODULE_LOAD_FAILED;
        r.load_us=elapsed_us(began);rejected.fetch_add(1);log::record(r,L"DLL load failed");return;
    }
    auto abi=symbol<SunwardScriptAbiFn>(entry->handle,"SunwardScriptAbi");
    auto init=symbol<SunwardScriptInitFn>(entry->handle,"SunwardScriptInit");
    entry->tick=symbol<SunwardScriptTickFn>(entry->handle,"SunwardScriptTick");
    entry->shutdown=symbol<SunwardScriptShutdownFn>(entry->handle,"SunwardScriptShutdown");
    entry->host_api = api;
    entry->host_api.module_context = entry.get();
    try {
        if(!abi||!init||!entry->shutdown||abi()!=SUNWARD_SCRIPT_ABI){
            r.state=SUNWARD_MODULE_ABI_REJECTED;r.load_us=elapsed_us(began);
            rejected.fetch_add(1);log::record(r,L"ABI rejected");return;
        }
        { CallbackScope scope(entry.get()); r.init_status=init(&entry->host_api); }
        // A caught service exception can revoke this module while Init itself
        // still returns OK. Such an Init must receive Shutdown, but may never
        // reactivate the revoked module or publish an ACTIVE record.
        if (r.init_status == SUNWARD_OK && !entry->active.load(std::memory_order_acquire)) {
            entry->phase = ModulePhase::Stopping;
            try { CallbackScope scope(entry.get()); entry->shutdown(); }
            catch (...) {
                entry->phase = ModulePhase::Stopped;
                callback_errors.fetch_add(1); rejected.fetch_add(1);
                r.load_us = elapsed_us(began); quarantine(*entry, r); entry.release(); return;
            }
            r.init_status = SUNWARD_INTERNAL_ERROR;
        }
        if(r.init_status!=SUNWARD_OK){
            remove_module_resources(entry.get());
            entry->phase = ModulePhase::Stopped;
            r.state=SUNWARD_MODULE_INIT_FAILED;r.load_us=elapsed_us(began);
            rejected.fetch_add(1);log::record(r,L"initialization rejected");return;
        }
    } catch(...) {
        remove_module_resources(entry.get());
        entry->phase = ModulePhase::Stopped;
        callback_errors.fetch_add(1);rejected.fetch_add(1);
        r.load_us=elapsed_us(began);quarantine(*entry,r);entry.release();return;
    }
    entry->phase = ModulePhase::Active;
    r.state=SUNWARD_MODULE_ACTIVE;r.load_us=elapsed_us(began);
    if(entry->tick)reg.ticking.push_back(entry.get());
    reg.modules.push_back(std::move(entry));
    count.store(static_cast<uint32_t>(reg.modules.size()),std::memory_order_release);
    tick_active.store(static_cast<uint32_t>(reg.ticking.size()),std::memory_order_release);
    log::record(r,L"loaded");
}
void clear_modules(){
    auto& reg=registry();
    reg.ticking.clear();tick_active.store(0,std::memory_order_release);
    while(!reg.modules.empty()){
        auto& m=*reg.modules.back();auto& r=reg.records[m.index];
        m.phase = ModulePhase::Stopping;
        remove_module_resources(&m); // revoke incoming work before the shutdown callback
        bool keep_module = false;
        try{CallbackScope scope(&m);m.shutdown();r.state=SUNWARD_MODULE_UNLOADED;}
        catch(...){callback_errors.fetch_add(1);quarantine(m,r);keep_module=true;}
        m.phase = ModulePhase::Stopped;
        if (keep_module) reg.modules.back().release();
        reg.modules.pop_back();
        count.store(static_cast<uint32_t>(reg.modules.size()),std::memory_order_release);
    }
}

}
