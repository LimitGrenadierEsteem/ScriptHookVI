#include "host_internal.h"
#include "runtime_extensions.h"
#include "manifest.h"
#include "status_overlay.h"
#include "status_overlay_model.h"
#include "game_version.h"
#include "console/console.h"
#include "sunward/sdk/configuration.h"
#include "sunward/sdk/host.h"
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <unordered_map>
static_assert(sizeof(SunwardGameIntegrationV1)==224,"Sunward game integration ABI layout");
namespace {
std::filesystem::path configured_game_executable;
std::mutex game_identity_mutex;
std::mutex module_diagnostics_mutex;
std::vector<SunwardModuleDiagnosticsV1> module_diagnostics_snapshot;
uint64_t diagnostics_generation=0, diagnostics_sample_ms=0;
uint64_t diagnostics_last_refresh=0; // owner thread, lifecycle Gate

void prepare_module_diagnostics(const std::vector<sunward::ScriptSpec>& plan){
    std::vector<SunwardModuleDiagnosticsV1> next(plan.size());
    for(size_t i=0;i<plan.size();++i){
        auto& m=next[i];const auto& spec=plan[i];
        m.size=sizeof(m);m.version=1;m.module_count=static_cast<uint32_t>(plan.size());
        const auto pe=sunward::game_version::inspect(spec.path);
        if(pe.has_resource){
            m.flags|=SUNWARD_MODULE_PE_VERSION_KNOWN;
            std::copy(std::begin(pe.file),std::end(pe.file),m.pe_file_version);
        }
        if(!spec.id.empty()){
            m.flags|=SUNWARD_MODULE_MANIFEST_PRESENT;
            const std::wstring id(spec.id.begin(),spec.id.end());
            const std::wstring version(spec.version.begin(),spec.version.end());
            wcsncpy_s(m.manifest_id,_countof(m.manifest_id),id.c_str(),_TRUNCATE);
            wcsncpy_s(m.declared_version,_countof(m.declared_version),version.c_str(),_TRUNCATE);
        }
        if(!spec.game_builds.empty()||!spec.game_file_versions.empty())
            m.flags|=SUNWARD_MODULE_COMPATIBILITY_DECLARED;
        m.info.v1=sunward::host::registry().records[i];
        m.info.v1.size=sizeof(m.info);
    }
    std::lock_guard<std::mutex> lock(module_diagnostics_mutex);
    diagnostics_sample_ms=GetTickCount64();
    ++diagnostics_generation;
    for(auto& m:next)m.generation=diagnostics_generation;
    module_diagnostics_snapshot.swap(next);
    diagnostics_last_refresh=0;
}
std::wstring plugin_pe_version(size_t index){
    std::lock_guard<std::mutex> lock(module_diagnostics_mutex);
    if(index>=module_diagnostics_snapshot.size())return L"UNKNOWN";
    const auto& m=module_diagnostics_snapshot[index];
    return sunward::sdk::version_text(m.pe_file_version,(m.flags&SUNWARD_MODULE_PE_VERSION_KNOWN)!=0);
}
SunwardGameIdentityV1 game_identity_snapshot{};
std::mutex game_integration_mutex;
SunwardGameIntegrationV1 game_integration_snapshot{};
void publish_integration(const SunwardGameIntegrationV1& value) {
    std::lock_guard<std::mutex> lock(game_integration_mutex);
    game_integration_snapshot=value;
}
bool valid_hex(const char* value,size_t length,size_t maximum) noexcept {
    if(!value)return false;
    size_t n=0;
    while(n<maximum&&value[n]) {
        const unsigned char c=static_cast<unsigned char>(value[n]);
        if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;
        ++n;
    }
    return n>=length&&n<maximum&&value[n]=='\0';
}
unsigned bit_count(uint64_t value) noexcept {
    unsigned count=0;while(value){count+=static_cast<unsigned>(value&1);value>>=1;}return count;
}
void log_host_capabilities() noexcept {
    struct Item{uint64_t bit;const wchar_t* name;};
    static constexpr Item items[]={
        {SUNWARD_CAP_GAME_THREAD,L"hook-owner-thread callback"},
        {SUNWARD_CAP_TASK_QUEUE,L"task queue"},
        {SUNWARD_CAP_SERVICES,L"versioned services"},
        {SUNWARD_CAP_MODULE_PROFILER,L"module profiler"},
        {SUNWARD_CAP_INPUT,L"input snapshot"},
        {SUNWARD_CAP_EXTENSIONS,L"extension query"},
        {SUNWARD_CAP_SERVICES_V2,L"services v2"},
        {SUNWARD_CAP_GAME_IDENTITY,L"outer executable identity (legacy)"},
        {SUNWARD_CAP_TITLE_VERSION,L"running title version query"},
        {SUNWARD_CAP_MODULE_DIAGNOSTICS,L"published module diagnostics"},
        {SUNWARD_CAP_RUNTIME_EVENTS,L"observed runtime events"},
        {SUNWARD_CAP_CONSOLE_COMMANDS,L"built-in console command registry"},
        {SUNWARD_CAP_GAME_INTEGRATION,L"guest API integration report"}
    };
    for(const auto& item:items){
        wchar_t line[192]{};
        swprintf_s(line,L"Host API %ls: %ls",item.name,
            (sunward::host::api.capabilities&item.bit)?L"CONNECTED":L"UNAVAILABLE");
        sunward::log::message(line);
    }
}
void log_game_integration(const SunwardGameIntegrationV1& info) noexcept {
    try {
        wchar_t line[768]{};
        swprintf_s(line,L"Guest PE: AMD64 | ImageBase=0x%llX | ImageSize=0x%X | EntryRVA=0x%X | Imports=%u/%u (HLE=%u, Host=%u, Title=%u, Missing=%u) | Modules=%u",
            static_cast<unsigned long long>(info.image_base),info.image_size,info.entry_rva,
            info.imports_total-info.imports_missing,info.imports_total,
            info.imports_hle,info.imports_host,info.imports_title,info.imports_missing,
            info.import_modules);
        sunward::log::message(line);
        swprintf_s(line,L"Guest DLL dependencies: %u modules | Imports=%u/%u (HLE=%u, Host=%u, Title=%u, Missing=%u) | Exports=%u | DelayImports=%u | TLSCallbacks=%u",
            info.dependency_modules,
            info.dependency_imports_total-info.dependency_imports_missing,
            info.dependency_imports_total,
            info.dependency_imports_hle,info.dependency_imports_host,
            info.dependency_imports_title,info.dependency_imports_missing,
            info.export_count,info.delay_import_count,info.tls_callback_count);
        sunward::log::message(line);
        const std::wstring build(info.build_blake3,info.build_blake3+64);
        sunward::log::message((L"Guest build BLAKE3: "+build).c_str());
        if(info.flags&SUNWARD_GAME_INTEGRATION_CODEVIEW_PRESENT){
            std::wstring key;
            for(const char* p=info.codeview_key;*p;++p)key.push_back(static_cast<unsigned char>(*p));
            sunward::log::message((L"Guest CodeView/PDB key: "+key+L" (matching PDB not verified)").c_str());
        } else {
            sunward::log::message(L"Guest CodeView/PDB identity: unavailable");
        }
        if(info.export_flags&SUNWARD_GAME_EXPORT_PC_ALLOCATION_HOOKS)
            sunward::log::message(L"Guest export present: __PcAllocationHooks__ (not a callable gameplay API)");
        struct Feature{uint64_t bit;const wchar_t* name;};
        static constexpr Feature features[]={
            {SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK,L"ORIGIN frame callback"},
            {SUNWARD_GAME_FEATURE_INPUT_SNAPSHOT,L"input snapshot"},
            {SUNWARD_GAME_FEATURE_SCALEFORM_UI,L"Scaleform UI"},
            {SUNWARD_GAME_FEATURE_NATIVE_INPUT,L"native input"},
            {SUNWARD_GAME_FEATURE_PROMPTS,L"prompt adapter"},
            {SUNWARD_GAME_FEATURE_NATIVE_FRONTEND,L"native frontend probe"},
            {SUNWARD_GAME_FEATURE_PC_MEMORY,L"pcvm memory API"},
            {SUNWARD_GAME_FEATURE_PC_GRAPHICS,L"pcgfx D3D12 API"},
            {SUNWARD_GAME_FEATURE_PC_DSP,L"pcds DSP API"},
            {SUNWARD_GAME_FEATURE_PC_STORAGE,L"pcio storage API"},
            {SUNWARD_GAME_FEATURE_PC_OPUS,L"pcop Opus API"},
            {SUNWARD_GAME_FEATURE_PC_AUDIO,L"pcau audio API"},
            {SUNWARD_GAME_FEATURE_PC_TEXTURE,L"pctex texture API"},
            {SUNWARD_GAME_FEATURE_PC_BVH,L"PcBvhBuilder API"},
            {SUNWARD_GAME_FEATURE_PC_FIDELITYFX,L"PcFidelityFX API"},
            {SUNWARD_GAME_FEATURE_PC_VIDEO,L"BinkPcBridge API"},
            {SUNWARD_GAME_FEATURE_HTTP,L"libHttpClient API"},
            {SUNWARD_GAME_FEATURE_GAMEINPUT,L"GameInput API"},
            {SUNWARD_GAME_FEATURE_PC_ALLOCATION_HOOKS,L"__PcAllocationHooks__ export"}
        };
        std::wstring connected;
        for(const auto& feature:features)if(info.features&feature.bit){
            if(!connected.empty())connected+=L", ";
            connected+=feature.name;
        }
        if(connected.empty())connected=L"none reported";
        sunward::log::message((L"Game/runtime API binding and adapter evidence: "+connected).c_str());
        sunward::log::message(L"Gameplay API status: Entity, Player and World interfaces are not exposed; ABI/object lifetime remains unverified. Script VM and game events: NOT_READY");
    } catch(...) {
        sunward::log::message(L"Guest API integration report formatting failed");
    }
}
void publish_identity(SunwardGameIdentityV1 value) {
    std::lock_guard<std::mutex> lock(game_identity_mutex);
    game_identity_snapshot=value;
}
void log_plugin_compatibility(const sunward::ScriptSpec& spec, bool compatible,
    bool guest_identity_known, const SunwardGameIntegrationV1& integration,
    const sunward::game_version::Version& executable_version, size_t index) {
    const auto declared=spec.version.empty()?std::wstring(L"UNKNOWN"):
        std::wstring(spec.version.begin(),spec.version.end());
    std::wstring message=spec.path.filename().wstring()+L": declared plugin version "+declared
        +L" | Plugin PE FileVersion: "+plugin_pe_version(index);
    if(!spec.game_builds.empty()){
        const std::wstring build=guest_identity_known
            ?std::wstring(integration.build_blake3,integration.build_blake3+64):L"UNKNOWN";
        message+=L" | Guest build BLAKE3: "+build+L" | Guest build compatibility: ";
        message+=guest_identity_known?(compatible?L"MATCH":L"REJECTED"):L"UNKNOWN";
    }else if(!spec.game_file_versions.empty()){
        message+=L" | Executable PE FileVersion: "
            +sunward::sdk::version_text(executable_version.file,executable_version.has_resource)
            +L" | Executable version compatibility: "
            +(executable_version.has_resource?(compatible?L"MATCH":L"REJECTED"):L"UNKNOWN");
    }else{
        message+=L" | Compatibility: UNDECLARED (legacy)";
    }
    sunward::log::message(message.c_str());
}
// Logging must remain safe on the error path, including malformed filenames,
// truncated UTF-8 and allocation failures. Manifest errors already omit JSON
// payloads; this final boundary keeps each diagnostic to one bounded line.
void log_initialization_error(const char* detail) noexcept {
    wchar_t reason[1025]{};
    const size_t bytes=detail?strnlen_s(detail,1024):0;
    const int converted=bytes?MultiByteToWideChar(CP_UTF8,0,detail,
        static_cast<int>(bytes),reason,1024):0;
    if(converted<=0)wcscpy_s(reason,L"unrecognized host error");
    for(auto& c:reason)
        if((c>0&&c<0x20)||c==0x7f||c==0x2028||c==0x2029)c=L' ';
    wchar_t message[1152]{};
    swprintf_s(message,L"Script Hook initialization failed: %ls%ls",reason,
        bytes==1024?L"...":L"");
    try { sunward::log::message(message); } catch(...) { /* best effort */ }
}

sunward::status_overlay::Settings prepare_overlay_settings(
    const wchar_t* game_directory) noexcept {
    try {
        static int module_anchor = 0;
        const auto path = sunward::sdk::configuration::adjacent_path(
            &module_anchor, L"ScriptHookVI.ini");
        if (!path.empty()) {
            const auto directory = path.parent_path();
            return sunward::status_overlay::prepare_settings(
                directory.c_str(), game_directory);
        }
    } catch (...) {
        // A cosmetic configuration failure must not undo the loaded host.
    }
    return sunward::status_overlay::load_settings(game_directory);
}
}
namespace sunward::host {
void clear_module_diagnostics() noexcept {
    try{
        std::lock_guard<std::mutex> lock(module_diagnostics_mutex);
        module_diagnostics_snapshot.clear();
        diagnostics_last_refresh=0;
    }catch(...){}
}
void refresh_module_diagnostics(bool force) noexcept {
    try{
        const auto now=GetTickCount64();
        if(!force&&now-diagnostics_last_refresh<250)return;
        std::unique_lock<std::mutex> lock(module_diagnostics_mutex,std::defer_lock);
        if(force)lock.lock();
        else if(!lock.try_lock())return;
        const auto& reg=registry();
        if(module_diagnostics_snapshot.size()!=reg.records.size())return;
        ++diagnostics_generation;
        diagnostics_sample_ms=now;diagnostics_last_refresh=now;
        for(size_t i=0;i<reg.records.size();++i){
            auto& m=module_diagnostics_snapshot[i];
            m.generation=diagnostics_generation;
            m.info.v1=reg.records[i];m.info.v1.size=sizeof(m.info);
            const auto& metrics=reg.module_metrics[i];
            m.info.task_calls=metrics.task_calls;
            m.info.task_total_us=metrics.task_total_us;
            m.info.task_max_us=metrics.task_max_us;
            m.info.service_calls=metrics.service_calls;
        }
    }catch(...){}
}
std::atomic<SunwardMonitorConfigureFn> monitor_configure{nullptr};
SunwardScriptHostV1 api{
    sizeof(SunwardScriptHostV1), SUNWARD_SCRIPT_ABI, log::message, nullptr,
    SunwardHookGetStats, nullptr,
    SUNWARD_CAP_GAME_THREAD | SUNWARD_CAP_TASK_QUEUE | SUNWARD_CAP_SERVICES | SUNWARD_CAP_MODULE_PROFILER | SUNWARD_CAP_INPUT | SUNWARD_CAP_EXTENSIONS | SUNWARD_CAP_SERVICES_V2 | SUNWARD_CAP_GAME_IDENTITY | SUNWARD_CAP_GAME_INTEGRATION | SUNWARD_CAP_TITLE_VERSION | SUNWARD_CAP_MODULE_DIAGNOSTICS | SUNWARD_CAP_RUNTIME_EVENTS | SUNWARD_CAP_CONSOLE_COMMANDS,
    is_game_thread, enqueue_task, register_service, call_service, get_input_snapshot, query_api, SunwardHookGetGameIdentity, SunwardHookGetGameIntegration, SunwardHookGetTitleVersion, SunwardHookGetModuleDiagnostics
};
}
using namespace sunward::host;
extern "C" uint32_t __cdecl SunwardHookAbi(){return SUNWARD_SCRIPT_ABI;}
extern "C" uint32_t __cdecl SunwardHookVersion(){return SUNWARD_HOOK_VERSION;}
extern "C" int32_t __cdecl SunwardHookGetGameIdentity(SunwardGameIdentityV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(game_identity_mutex);
    *out=game_identity_snapshot;
    return out->size?SUNWARD_OK:SUNWARD_NOT_READY;
}
extern "C" int32_t __cdecl SunwardHookGetGameIntegration(SunwardGameIntegrationV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(game_integration_mutex);
    *out=game_integration_snapshot;
    return out->size?SUNWARD_OK:SUNWARD_NOT_READY;
}
extern "C" int32_t __cdecl SunwardHookGetTitleVersion(SunwardTitleVersionV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(game_integration_mutex);
    *out={};
    if(!owner.load(std::memory_order_acquire))return SUNWARD_NOT_READY;
    *out=sunward::game_version::running_title(game_integration_snapshot);
    return SUNWARD_OK;
}
extern "C" int32_t __cdecl SunwardHookConfigureGameIntegration(const SunwardGameIntegrationV1* info){
    Gate gate;
    if(!gate.acquired||owner.load(std::memory_order_acquire)
        ||quarantined.load(std::memory_order_acquire))return SUNWARD_BUSY;
    if(!info){publish_integration({});return SUNWARD_OK;}
    if(info->size<sizeof(*info)||info->version!=SUNWARD_GAME_INTEGRATION_VERSION)return SUNWARD_INVALID_ARGUMENT;
    const uint64_t main_sum=static_cast<uint64_t>(info->imports_hle)+info->imports_host
        +info->imports_title+info->imports_missing;
    const uint64_t dependency_sum=static_cast<uint64_t>(info->dependency_imports_hle)
        +info->dependency_imports_host+info->dependency_imports_title
        +info->dependency_imports_missing;
    if(info->machine!=SUNWARD_GAME_MACHINE_X64||!info->image_base||!info->image_size
        ||!(info->flags&SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE)
        ||!valid_hex(info->build_blake3,64,sizeof(info->build_blake3))
        ||((info->flags&SUNWARD_GAME_INTEGRATION_CODEVIEW_PRESENT)
            &&!valid_hex(info->codeview_key,32,sizeof(info->codeview_key)))
        ||info->imports_total!=main_sum||info->dependency_imports_total!=dependency_sum
        ||info->import_modules>4096||info->dependency_modules>4096
        ||info->imports_total>1000000||info->dependency_imports_total>1000000)
        return SUNWARD_INVALID_ARGUMENT;
    auto copy=*info;copy.size=sizeof(copy);
    for(auto& c:copy.build_blake3)if(c>='A'&&c<='F')c=static_cast<char>(c-'A'+'a');
    publish_integration(copy);
    return SUNWARD_OK;
}
extern "C" int32_t __cdecl SunwardHookGetStats(SunwardHookStatsV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    *out={sizeof(*out),SUNWARD_SCRIPT_ABI,SUNWARD_HOOK_VERSION,discovered.load(),count.load(),rejected.load(),tick_active.load(),quarantined.load(),
        ticks.load(),callbacks.load(),callback_errors.load(),tick_total_us.load(),tick_max_us.load()};
    if (out_size >= sizeof(SunwardHookStatsV2)) {
        auto* v2 = reinterpret_cast<SunwardHookStatsV2*>(out);
        v2->tasks_queued = tasks_queued.load();
        v2->tasks_executed = tasks_executed.load();
        v2->task_errors = task_errors.load();
        v2->services_called = services_called.load();
        v2->v1.size = sizeof(SunwardHookStatsV2);
    }
    if(out_size>=sizeof(SunwardHookStatsV3)){
        auto* v3=reinterpret_cast<SunwardHookStatsV3*>(out);
        v3->session_flags=0;v3->reserved=0;
        v3->session_uptime_ms=0;v3->completed_ticks=0;v3->input_publications=0;
        v3->last_tick_age_ms=SUNWARD_SESSION_AGE_UNKNOWN;
        v3->last_input_age_ms=SUNWARD_SESSION_AGE_UNKNOWN;
        if(owner.load(std::memory_order_acquire)){
            v3->session_flags=SUNWARD_SESSION_ACTIVE;
            const auto start=session_started_ms.load(std::memory_order_relaxed);
            const auto now=GetTickCount64();
            v3->session_uptime_ms=now>=start?now-start:0;
            v3->completed_ticks=completed_ticks.load(std::memory_order_acquire);
            if(v3->completed_ticks){
                const auto last=last_tick_ms.load(std::memory_order_acquire);
                v3->session_flags|=SUNWARD_SESSION_FRAME_OBSERVED;
                v3->last_tick_age_ms=now>=last?now-last:0;
            }
            input_health(*v3);
        }
        v3->v2.v1.size=sizeof(SunwardHookStatsV3);
    }
    return SUNWARD_OK;
}
extern "C" int32_t __cdecl SunwardHookGetModuleDiagnostics(uint32_t index, SunwardModuleDiagnosticsV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    *out={};
    try{
        std::unique_lock<std::mutex> lock(module_diagnostics_mutex,std::try_to_lock);
        if(!lock.owns_lock())return SUNWARD_BUSY;
        if(index>=module_diagnostics_snapshot.size())return SUNWARD_INVALID_ARGUMENT;
        *out=module_diagnostics_snapshot[index];
        const auto now=GetTickCount64();
        out->sample_age_ms=now>=diagnostics_sample_ms?now-diagnostics_sample_ms:0;
        return SUNWARD_OK;
    }catch(...){return SUNWARD_INTERNAL_ERROR;}
}
extern "C" int32_t __cdecl SunwardHookGetModuleInfo(uint32_t index,SunwardModuleInfoV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    try{
        const auto& records=registry().records;
        if(index>=records.size())return SUNWARD_INVALID_ARGUMENT;
        *out=records[index];
        if (out_size >= sizeof(SunwardModuleInfoV2)) {
            const auto& metrics = registry().module_metrics[index];
            auto* v2 = reinterpret_cast<SunwardModuleInfoV2*>(out);
            v2->task_calls = metrics.task_calls;
            v2->task_total_us = metrics.task_total_us;
            v2->task_max_us = metrics.task_max_us;
            v2->service_calls = metrics.service_calls;
            v2->v1.size = sizeof(SunwardModuleInfoV2);
        }
        return SUNWARD_OK;
    }catch(...){return SUNWARD_INTERNAL_ERROR;}
}
extern "C" int32_t __cdecl SunwardHookConfigureMonitor(SunwardMonitorControlFn control){
    Gate gate;if(!gate.acquired||owner.load()||quarantined.load())return SUNWARD_BUSY;
    api.monitor_control=control;return SUNWARD_OK;
}
extern "C" int32_t __cdecl SunwardHookConfigureMonitorDisplay(SunwardMonitorConfigureFn configure){
    Gate gate;if(!gate.acquired||owner.load()||quarantined.load())return SUNWARD_BUSY;
    monitor_configure.store(configure,std::memory_order_release);return SUNWARD_OK;
}
extern "C" int32_t __cdecl SunwardHookConfigureGameExecutable(const wchar_t* exe_path) {
    Gate gate;
    if (!gate.acquired || owner.load(std::memory_order_acquire)
        || quarantined.load(std::memory_order_acquire)) return SUNWARD_BUSY;
    if (!exe_path) {
        configured_game_executable.clear();
        return SUNWARD_OK;
    }
    const auto length = wcsnlen_s(exe_path, 32768);
    if (!length || length >= 32768) return SUNWARD_INVALID_ARGUMENT;
    try {
        fs::path executable(exe_path);
        if (!executable.is_absolute() || _wcsicmp(executable.extension().c_str(), L".exe") != 0
            || !ordinary_path(executable, false))
            return SUNWARD_INVALID_ARGUMENT;
        configured_game_executable = std::move(executable);
        return SUNWARD_OK;
    } catch (...) {
        return SUNWARD_INTERNAL_ERROR;
    }
}
extern "C" uint32_t __cdecl SunwardHookLoadedCount(){return count.load(std::memory_order_acquire);}
extern "C" int32_t __cdecl SunwardHookInitialize(const wchar_t* game_directory){
    Gate gate;if(!gate.acquired||owner.load()||quarantined.load())return SUNWARD_BUSY;
    if(!game_directory||!*game_directory)return SUNWARD_INVALID_ARGUMENT;
    try{
        fs::path root(game_directory);
        if(!root.is_absolute()||!ordinary_path(root,true))return SUNWARD_INVALID_ARGUMENT;
        auto scripts=root/L"scripts";
        std::error_code ec;fs::create_directory(scripts,ec);
        if(ec||!ordinary_path(scripts,true))return SUNWARD_IO_ERROR;
        fs::path executable = root / L"GTA6.exe";
        if (!configured_game_executable.empty()) {
            // An untrusted caller cannot submit an unrelated EXE and have its
            // VERSIONINFO logged as if it were the selected game.
            std::error_code compared;
            if (!fs::equivalent(root, configured_game_executable.parent_path(), compared)
                || compared) return SUNWARD_INVALID_ARGUMENT;
            executable = configured_game_executable;
        }
        std::vector<fs::path> paths;
        bool obsolete_console_found=false;
        for(const auto& file:fs::directory_iterator(scripts)){
            auto p=file.path();
            if(_wcsicmp(p.extension().c_str(),L".asi")!=0||!ordinary_path(p,false))continue;
            const auto filename=p.filename();
            if(_wcsicmp(filename.c_str(),L"SunwardDeveloperConsole.asi")==0
                ||_wcsicmp(filename.c_str(),L"DeveloperConsole.asi")==0){
                obsolete_console_found=true;continue;
            }
            paths.push_back(std::move(p));
        }
        std::sort(paths.begin(),paths.end());
        sunward::log::open(root);
        sunward::log::message(L"Script Hook VI " SUNWARD_HOOK_VERSION_TEXT
            L" initializing inside Sunward PC runtime (ABI 1)");
        if(obsolete_console_found)
            sunward::log::message(L"Legacy DeveloperConsole ASI ignored; console is built into ScriptHookVI.dll");
        const auto game = sunward::game_version::inspect(executable);
        publish_identity(sunward::game_version::identity(executable,game,!configured_game_executable.empty()));
        sunward::log::message(configured_game_executable.empty()
            ? L"Game identity path: legacy GTA6.exe fallback"
            : L"Game identity path: runtime-selected executable");
        const auto version_line = sunward::game_version::describe(executable, game);
        sunward::log::message(version_line.c_str());
        log_host_capabilities();
        SunwardGameIntegrationV1 integration{};
        {
            std::lock_guard<std::mutex> lock(game_integration_mutex);
            integration=game_integration_snapshot;
        }
        if(integration.size){
            log_game_integration(integration);
        } else {
            sunward::log::message(L"Guest API integration report: NOT SUPPLIED by runtime; only executable PE identity is known");
            sunward::log::message(L"Gameplay API status: Entity, Player and World interfaces are not exposed; ABI/object lifetime remains unverified. Script VM and game events: NOT_READY");
        }
        const auto title_version=sunward::game_version::running_title(integration);
        sunward::log::message(sunward::game_version::describe_title(title_version).c_str());
        const auto plan=sunward::plan_scripts(scripts,paths);
        paths.clear();
        std::unordered_map<std::string,size_t> indices;
        indices.reserve(plan.size());
        for(size_t i=0;i<plan.size();++i){
            paths.push_back(plan[i].path);
            if(!plan[i].id.empty())indices.emplace(plan[i].id,i);
        }
        auto& reg=registry();
        reg.modules.reserve(paths.size());reg.ticking.reserve(paths.size());
        reg.records.assign(paths.size(),{});
        reg.module_metrics.assign(paths.size(),{});
        extensions::reset();
        reset_stats();
        reset_input_snapshot();
        for(size_t i=0;i<paths.size();++i){
            auto& r=reg.records[i];r.size=sizeof(r);r.state=SUNWARD_MODULE_DISCOVERED;
            wcsncpy_s(r.name,_countof(r.name),paths[i].filename().c_str(),_TRUNCATE);
        }
        prepare_module_diagnostics(plan);
        discovered.store(static_cast<uint32_t>(paths.size()),std::memory_order_release);
        owner.store(GetCurrentThreadId(),std::memory_order_release);
        for(size_t i=0;i<paths.size();++i){
            if(!plan[i].enabled){reg.records[i].state=SUNWARD_MODULE_DISABLED;sunward::log::record(reg.records[i],L"disabled by manifest");continue;}
            const bool guest_identity_known=integration.size
                &&(integration.flags&SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE)
                &&integration.build_blake3[0];
            const bool guest_compatible=plan[i].game_builds.empty()
                ||(guest_identity_known&&std::find(plan[i].game_builds.begin(),
                    plan[i].game_builds.end(),std::string(integration.build_blake3))!=plan[i].game_builds.end());
            const bool executable_compatible=plan[i].game_file_versions.empty()
                ||(game.has_resource&&std::any_of(plan[i].game_file_versions.begin(),plan[i].game_file_versions.end(),
                    [&](const auto& v){return std::equal(v.begin(),v.end(),game.file);}));
            const bool compatible=guest_compatible&&executable_compatible;
            log_plugin_compatibility(plan[i],compatible,guest_identity_known,integration,game,i);
            if(!compatible){
                auto& r=reg.records[i];r.state=SUNWARD_MODULE_GAME_VERSION_REJECTED;
                r.init_status=SUNWARD_UNSUPPORTED;rejected.fetch_add(1);
                const wchar_t* reason=!plan[i].game_builds.empty()
                    ?(guest_identity_known?L"guest build BLAKE3 incompatible":L"guest build identity UNKNOWN; version-dependent module not loaded")
                    :(game.has_resource?L"executable PE FileVersion incompatible":L"executable PE FileVersion UNKNOWN; version-dependent module not loaded");
                sunward::log::record(r,reason);
                continue;
            }
            bool ready=true;
            for(const auto& dep:plan[i].dependencies){
                auto found=indices.find(dep);
                if(found==indices.end()||found->second>=i||reg.records[found->second].state!=SUNWARD_MODULE_ACTIVE){ready=false;break;}
            }
            if(!ready){reg.records[i].state=SUNWARD_MODULE_DEPENDENCY_FAILED;rejected.fetch_add(1);sunward::log::record(reg.records[i],L"dependency unavailable");continue;}
            try{load_script(paths[i],i);}
            catch(...){reg.records[i].state=SUNWARD_MODULE_INIT_FAILED;rejected.fetch_add(1);sunward::log::record(reg.records[i],L"host allocation failure");}
        }
        refresh_module_diagnostics(true);
        // Resolve the running DLL rather than the process/CWD. Configuration is
        // created only after host initialization succeeded, never by ABI queries.
        auto overlay_settings = prepare_overlay_settings(game_directory);
        auto game_label=sunward::sdk::version_text(title_version.package_version,
            (title_version.flags&SUNWARD_TITLE_PACKAGE_VERSION_KNOWN)!=0);
        if(title_version.flags&SUNWARD_TITLE_BUILD_KNOWN){
            game_label+=L" | ";
            game_label+=std::wstring(title_version.build_blake3,title_version.build_blake3+8);
        }
        wcsncpy_s(overlay_settings.game_version,_countof(overlay_settings.game_version),game_label.c_str(),_TRUNCATE);
        if(integration.size){
            const auto total=integration.imports_total+integration.dependency_imports_total;
            const auto missing=integration.imports_missing+integration.dependency_imports_missing;
            wchar_t api_summary[64]{};
            swprintf_s(api_summary,L"API %u/%u bound | %u reported",
                total-missing,total,bit_count(integration.features));
            wcsncpy_s(overlay_settings.api_summary,_countof(overlay_settings.api_summary),api_summary,_TRUNCATE);
        }else{
            wcscpy_s(overlay_settings.api_summary,L"Guest API report unavailable");
        }
        if (!sunward::status_overlay::start(SunwardHookGetStats, game_directory,
                &overlay_settings)) {
            sunward::log::message(L"Script Hook VI loaded; status overlay will retry on game ticks");
        } else {
            sunward::log::message(L"Script Hook VI " SUNWARD_HOOK_VERSION_TEXT L" loaded");
        }
        if(overlay_settings.console_enabled){
            const auto console_result=sunward::console::start(&api);
            if(console_result!=SUNWARD_OK)
                sunward::log::message(L"Built-in Developer Console unavailable; Hook and ASIs remain active");
        }else sunward::log::message(L"Built-in Developer Console disabled by configuration");
        wchar_t result[160]{};
        swprintf_s(result,L"Script Hook initialization OK | Loaded: %u | Rejected: %u | Discovered: %u",
            count.load(),rejected.load(),discovered.load());
        sunward::log::message(result);
        return SUNWARD_OK;
    }catch(...){
        // No callback has been dispatched until the full discovery registry
        // is allocated. Avoid allocating the registry again on failure.
        try { throw; }
        catch(const std::exception& error) { log_initialization_error(error.what()); }
        catch(...) { log_initialization_error("unrecognized host error"); }
        sunward::console::stop();
        if(owner.load())clear_modules();
        extensions::reset();
        clear_module_diagnostics();
        publish_identity({});
        publish_integration({});
        reset_input_snapshot();
        sunward::log::close();
        owner.store(0,std::memory_order_release);
        return SUNWARD_INTERNAL_ERROR;
    }
}
extern "C" int32_t __cdecl SunwardHookShutdown(){
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    const auto thread=owner.load(std::memory_order_acquire);
    if(!thread)return quarantined.load()?SUNWARD_INTERNAL_ERROR:SUNWARD_NOT_READY;
    if(thread!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    sunward::console::stop();sunward::status_overlay::stop();extensions::stopping();clear_modules();extensions::reset();refresh_module_diagnostics(true);publish_identity({});publish_integration({});reset_input_snapshot();sunward::log::message(L"Script Hook shutdown");sunward::log::close();owner.store(0,std::memory_order_release);
    return quarantined.load()?SUNWARD_INTERNAL_ERROR:SUNWARD_OK;
}
