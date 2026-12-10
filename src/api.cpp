#include "host_internal.h"
#include "runtime_extensions.h"
#include "gameplay_bridge.h"
#include "gameplay_commands.h"
#include <algorithm>
#include <cwchar>
#include <cstring>

static_assert(sizeof(SunwardInputPadV1) == 28);
static_assert(sizeof(SunwardInputKeyV1) == 16);
static_assert(sizeof(SunwardInputSnapshotV1) == 1168);
static_assert(sizeof(SunwardMonitorSettingsV1) == 16);
static_assert(sizeof(SunwardMonitorApiV1) == 24);

namespace sunward::host {
namespace {
std::mutex input_mutex;
SunwardInputSnapshotV1 latest_input{};
uint64_t input_publications=0, last_input_ms=0;
uint64_t source_samples=0, source_observed_ms=0;
bool source_available=false;
SunwardFrameContextV1 frame_context{}; // owner thread, lifecycle Gate
uint64_t previous_frame_sample=0;
void fill_input_health_locked(SunwardInputHealthV1& out,uint64_t now){
    out={};out.size=sizeof(out);out.version=1;
    out.publication_age_ms=out.source_observed_age_ms=SUNWARD_SESSION_AGE_UNKNOWN;
    out.publications=input_publications;out.source_samples=source_samples;
    if(input_publications){
        out.flags|=SUNWARD_INPUT_HEALTH_PUBLISHED;
        out.publication_age_ms=now>=last_input_ms?now-last_input_ms:0;
        if(latest_input.available){
            out.flags|=SUNWARD_INPUT_HEALTH_AVAILABLE;
            out.connected_pads=latest_input.connected_pads;
            out.key_count=latest_input.key_count;
        }
    }
    if(source_available&&input_publications){
        out.flags|=SUNWARD_INPUT_HEALTH_SOURCE_OBSERVED;
        out.source_timestamp_us=latest_input.timestamp_us;
        out.source_observed_age_ms=now>=source_observed_ms?now-source_observed_ms:0;
    }
}
bool input_available_seen=false;
thread_local uint32_t service_depth = 0;
thread_local bool monitor_configuring = false;
// Match the context against a host-established callback before touching it.
// A stale or foreign context cannot be used to enter another module's services.
Module* callback_from(void* context, bool allow_stopping = false) {
    auto* module = current_module;
    if (!module || module->host_api.module_context != context
        || !busy.load(std::memory_order_acquire)) return nullptr;
    if (allow_stopping && module->phase == ModulePhase::Stopping) return module;
    return module->active.load(std::memory_order_acquire) ? module : nullptr;
}
struct ServiceScope {
    CallbackScope callback;
    explicit ServiceScope(Module* module) : callback(module) { ++service_depth; }
    ~ServiceScope() { --service_depth; }
};
Module* module_from(void* context) {
    auto* module = static_cast<Module*>(context);
    if (!module || module->magic != Module::magic_value) return nullptr;
    if (!module->active.load(std::memory_order_acquire)) return nullptr;
    return module;
}
bool valid_service_name(const wchar_t* name, size_t& length) {
    if (!name) return false;
    length = wcsnlen_s(name, 64);
    if (length == 0 || length >= 64) return false;
    for (size_t i = 0; i < length; ++i) {
        if (name[i] < 0x21 || name[i] > 0x7e) return false;
    }
    return true;
}
bool pop_task(Task& out) {
    auto& reg = registry();
    std::lock_guard<std::mutex> lock(reg.task_mutex);
    size_t selected = SUNWARD_TASK_QUEUE_CAPACITY;
    const auto frame = ticks.load(std::memory_order_relaxed);
    auto score = [frame](const Task& task) {
        const auto age = frame >= task.enqueued_frame ? frame - task.enqueued_frame : 0;
        return task.priority + static_cast<uint32_t>(std::min<uint64_t>(age / 8, 3));
    };
    for (size_t i = 0; i < SUNWARD_TASK_QUEUE_CAPACITY; ++i) {
        const auto& task = reg.tasks[i];
        if (!task.callback) continue;
        if (selected == SUNWARD_TASK_QUEUE_CAPACITY
            || score(task) > score(reg.tasks[selected])
            || (score(task) == score(reg.tasks[selected])
                && task.sequence < reg.tasks[selected].sequence)) {
            selected = i;
        }
    }
    if (selected == SUNWARD_TASK_QUEUE_CAPACITY) return false;
    out = reg.tasks[selected];
    reg.tasks[selected] = {};
    --reg.task_count;
    if (--out.module->pending_tasks == 0) --reg.pending_modules;
    return true;
}
}

int32_t __cdecl is_game_thread(void* context) {
    if (owner.load(std::memory_order_acquire) != GetCurrentThreadId()) return 0;
    if (current_module) return callback_from(context, true) ? 1 : 0;
    return module_from(context) ? 1 : 0;
}

int32_t __cdecl enqueue_task(void* context, SunwardTaskFn callback,
    void* callback_context, uint32_t priority) {
    auto* module = module_from(context);
    if (!module) return SUNWARD_NOT_READY;
    if (!callback || priority > 3) return SUNWARD_INVALID_ARGUMENT;
    auto& reg = registry();
    std::lock_guard<std::mutex> lock(reg.task_mutex);
    if (!module->active.load(std::memory_order_acquire)) return SUNWARD_NOT_READY;
    if (reg.task_count >= SUNWARD_TASK_QUEUE_CAPACITY) return SUNWARD_BUSY;
    // Keep one admission slot for each loaded module with no pending task.
    // A producer already in the queue may share the remaining capacity, but
    // cannot repeatedly take the only opportunity of a later Tick producer.
    // Idle modules deliberately retain their reservation; BUSY means retry.
    const auto loaded = static_cast<size_t>(count.load(std::memory_order_acquire));
    const auto reserved = loaded > reg.pending_modules
        ? std::min<size_t>(loaded - reg.pending_modules, SUNWARD_TASK_QUEUE_CAPACITY) : 0;
    if (module->pending_tasks != 0 && reg.task_count >= SUNWARD_TASK_QUEUE_CAPACITY - reserved)
        return SUNWARD_BUSY;
    for (auto& slot : reg.tasks) {
        if (slot.callback) continue;
        slot = {module, callback, callback_context, priority, reg.next_task_sequence++, ticks.load(std::memory_order_relaxed)};
        ++reg.task_count;
        if (module->pending_tasks++ == 0) ++reg.pending_modules;
        tasks_queued.fetch_add(1, std::memory_order_relaxed);
        return SUNWARD_OK;
    }
    return SUNWARD_BUSY;
}

static int32_t register_service_impl(void* context, const wchar_t* name,
    uint32_t version, uint32_t major, uint32_t minor,
    SunwardServiceFn callback, void* service_context) {
    if (owner.load(std::memory_order_acquire) != GetCurrentThreadId())
        return SUNWARD_WRONG_THREAD;
    auto* module = callback_from(context);
    if (!module || module->phase != ModulePhase::Initializing) return SUNWARD_NOT_READY;
    size_t length = 0;
    if (!valid_service_name(name, length) || (!version && !major) || !callback)
        return SUNWARD_INVALID_ARGUMENT;
    auto& reg = registry();
    try {
        std::lock_guard<std::mutex> lock(reg.service_mutex);
        const auto duplicate = std::find_if(reg.services.begin(), reg.services.end(),
            [&](const Service& service) { return service.name == name && service.major == major; });
        if (duplicate != reg.services.end()) return SUNWARD_BUSY;
        reg.services.push_back({std::wstring(name, length), version, module, callback, service_context, major, minor});
        return SUNWARD_OK;
    } catch (...) {
        return SUNWARD_INTERNAL_ERROR;
    }
}

static int32_t call_service_impl(void* context, const wchar_t* name,
    uint32_t min_version, uint32_t major, uint32_t minimum_minor,
    const void* request, uint32_t request_size, void* response, uint32_t response_size,
    uint32_t* actual_version, SunwardServiceVersionV2* actual_v2) {
    if (actual_version) *actual_version = 0;
    if (actual_v2) *actual_v2 = {};
    if (owner.load(std::memory_order_acquire) != GetCurrentThreadId())
        return SUNWARD_WRONG_THREAD;
    auto* caller = callback_from(context, true);
    if (!caller) return SUNWARD_NOT_READY;
    size_t length = 0;
    if (!valid_service_name(name, length) || (request_size && !request)
        || (response_size && !response)) return SUNWARD_INVALID_ARGUMENT;
    if (service_depth >= SUNWARD_SERVICE_CALL_DEPTH_LIMIT) return SUNWARD_BUSY;

    Module* provider = nullptr;
    SunwardServiceFn callback = nullptr;
    void* service_context = nullptr;
    uint32_t version = 0;
    uint32_t minor = 0;
    {
        auto& reg = registry();
        std::lock_guard<std::mutex> lock(reg.service_mutex);
        const auto found = std::find_if(reg.services.begin(), reg.services.end(),
            [&](const Service& service) {
                return service.name == name && service.major == major
                    && (major ? service.minor >= minimum_minor : service.version >= min_version)
                    && service.provider->active.load(std::memory_order_acquire);
            });
        if (found == reg.services.end()) return SUNWARD_NOT_READY;
        provider = found->provider;
        callback = found->callback;
        service_context = found->context;
        version = found->version;
        minor = found->minor;
    }

    if (actual_version) *actual_version = version;
    if (actual_v2) *actual_v2 = {major, minor};
    ++registry().module_metrics[caller->index].service_calls;
    services_called.fetch_add(1, std::memory_order_relaxed);
    ServiceScope scope(provider);
    int32_t result = SUNWARD_INTERNAL_ERROR;
    try {
        result = callback(service_context, request, request_size, response, response_size);
    } catch (...) {
        callback_errors.fetch_add(1, std::memory_order_relaxed);
        auto& record = registry().records[provider->index];
        record.state = SUNWARD_MODULE_TICK_DISABLED;
        provider->tick = nullptr;
        log::record(record, L"service disabled after C++ exception");
        remove_module_resources(provider);
    }
    return result;
}

int32_t __cdecl register_service(void* context, const wchar_t* name,
    uint32_t version, SunwardServiceFn callback, void* service_context) {
    return register_service_impl(context, name, version, 0, 0, callback, service_context);
}

int32_t __cdecl call_service(void* context, const wchar_t* name,
    uint32_t min_version, const void* request, uint32_t request_size,
    void* response, uint32_t response_size, uint32_t* actual_version) {
    return call_service_impl(context, name, min_version, 0, 0,
        request, request_size, response, response_size, actual_version, nullptr);
}

static int32_t __cdecl register_service_v2(void* context, const wchar_t* name,
    SunwardServiceVersionV2 version, SunwardServiceFn callback, void* service_context) {
    if (!version.major) return SUNWARD_INVALID_ARGUMENT;
    return register_service_impl(context, name, 0, version.major, version.minor, callback, service_context);
}

static int32_t __cdecl call_service_v2(void* context, const wchar_t* name,
    uint32_t major, uint32_t minimum_minor, const void* request, uint32_t request_size,
    void* response, uint32_t response_size, SunwardServiceVersionV2* actual_version) {
    if (!major) {
        if (actual_version) *actual_version = {};
        return SUNWARD_INVALID_ARGUMENT;
    }
    return call_service_impl(context, name, 0, major, minimum_minor,
        request, request_size, response, response_size, nullptr, actual_version);
}

static int32_t __cdecl configure_monitor_display(void* context,
    const SunwardMonitorSettingsV1* settings, uint32_t settings_size) {
    if (owner.load(std::memory_order_acquire) != GetCurrentThreadId())
        return SUNWARD_WRONG_THREAD;
    // Validate the host-established callback before inspecting a caller's
    // context or settings. Shutdown/revoked modules cannot change the display.
    if (!callback_from(context)) return SUNWARD_NOT_READY;
    if (!settings || settings_size != sizeof(SunwardMonitorSettingsV1))
        return SUNWARD_INVALID_ARGUMENT;
    SunwardMonitorSettingsV1 copied{};
    std::memcpy(&copied, settings, sizeof(copied));
    if (copied.size != sizeof(copied)
        || copied.version != SUNWARD_MONITOR_SETTINGS_VERSION
        || copied.detail_level > SUNWARD_MONITOR_DETAILED
        || copied.dock_side > SUNWARD_MONITOR_RIGHT)
        return SUNWARD_INVALID_ARGUMENT;
    const auto configure = monitor_configure.load(std::memory_order_acquire);
    if (!configure) return SUNWARD_UNSUPPORTED;
    if (monitor_configuring) return SUNWARD_BUSY;
    struct ConfigureScope {
        ConfigureScope() { monitor_configuring = true; }
        ~ConfigureScope() { monitor_configuring = false; }
    } scope;
    // Never pass through the module's borrowed buffer. Runtime callbacks must
    // consume this synchronous copy, and may not reenter this operation.
    try { return configure(&copied, sizeof(copied)); }
    catch (...) {
        callback_errors.fetch_add(1, std::memory_order_relaxed);
        return SUNWARD_INTERNAL_ERROR;
    }
}

int32_t __cdecl subscribe_runtime_events(void* context,uint32_t mask,SunwardRuntimeEventFn fn,void* data){
    if(owner.load(std::memory_order_acquire)!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    auto* module=callback_from(context);
    if(!module||module->phase!=ModulePhase::Initializing)return SUNWARD_NOT_READY;
    return extensions::subscribe(module,mask,fn,data);
}
int32_t __cdecl register_console_command(void* context,const wchar_t* name,const wchar_t* description,
    SunwardConsoleCommandFn fn,void* data){
    if(owner.load(std::memory_order_acquire)!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    auto* module=callback_from(context);
    if(!module||module->phase!=ModulePhase::Initializing)return SUNWARD_NOT_READY;
    return extensions::register_command(module,name,description,fn,data);
}
int32_t __cdecl get_frame_context(void* context,SunwardFrameContextV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    *out={};
    if(owner.load(std::memory_order_acquire)!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    if(!callback_from(context,true)||!frame_context.size)return SUNWARD_NOT_READY;
    *out=frame_context;
    return SUNWARD_OK;
}
int32_t __cdecl query_api(void* context, const wchar_t* name, uint32_t major,
    uint32_t minimum_minor, void* out, uint32_t out_size) {
    if (owner.load(std::memory_order_acquire) != GetCurrentThreadId())
        return SUNWARD_WRONG_THREAD;
    if (!callback_from(context, true)) return SUNWARD_NOT_READY;
    size_t length = 0;
    if (!valid_service_name(name, length) || !major || !out)
        return SUNWARD_INVALID_ARGUMENT;
    if (wcscmp(name, SUNWARD_MONITOR_API_NAME) == 0) {
        if (major != 1 || minimum_minor > 0) return SUNWARD_UNSUPPORTED;
        if (out_size < sizeof(SunwardMonitorApiV1)) return SUNWARD_INVALID_ARGUMENT;
        const SunwardMonitorApiV1 table{sizeof(SunwardMonitorApiV1), 1, 0, 0,
            configure_monitor_display};
        std::memcpy(out, &table, sizeof(table));
        return SUNWARD_OK;
    }
    if(wcscmp(name,SUNWARD_RUNTIME_EVENTS_API_NAME)==0){
        if(major!=1||minimum_minor>1)return SUNWARD_UNSUPPORTED;
        if(out_size<sizeof(SunwardRuntimeEventsApiV1))return SUNWARD_INVALID_ARGUMENT;
        const SunwardRuntimeEventsApiV1 table{{sizeof(table),1,1,0},subscribe_runtime_events};
        std::memcpy(out,&table,sizeof(table));return SUNWARD_OK;
    }
    if(wcscmp(name,SUNWARD_FRAME_API_NAME)==0){
        if(major!=1||minimum_minor>0)return SUNWARD_UNSUPPORTED;
        if(out_size<sizeof(SunwardFrameApiV1))return SUNWARD_INVALID_ARGUMENT;
        const SunwardFrameApiV1 table{{sizeof(table),1,0,0},get_frame_context};
        std::memcpy(out,&table,sizeof(table));return SUNWARD_OK;
    }
    if(wcscmp(name,SUNWARD_CONSOLE_API_NAME)==0){
        if(major!=1||minimum_minor>0)return SUNWARD_UNSUPPORTED;
        if(out_size<sizeof(SunwardConsoleApiV1))return SUNWARD_INVALID_ARGUMENT;
        const SunwardConsoleApiV1 table{{sizeof(table),1,0,0},register_console_command};
        std::memcpy(out,&table,sizeof(table));return SUNWARD_OK;
    }
    if (wcscmp(name, SUNWARD_GAMEPLAY_COMMANDS_API_NAME) == 0)
        return gameplay_commands::query(context, major, minimum_minor, out, out_size);
    if (wcscmp(name, SUNWARD_ENTITY_API_NAME) == 0
        || wcscmp(name, SUNWARD_PLAYER_API_NAME) == 0
        || wcscmp(name, SUNWARD_WORLD_API_NAME) == 0)
        return gameplay::query(context, name, major, minimum_minor, out, out_size);
    if (wcscmp(name, SUNWARD_SCRIPT_VM_API_NAME) == 0
        || wcscmp(name, SUNWARD_GAME_EVENTS_API_NAME) == 0) return SUNWARD_NOT_READY;
    if (wcscmp(name, SUNWARD_SERVICES_API_NAME) != 0 || major != 1 || minimum_minor > 0)
        return SUNWARD_UNSUPPORTED;
    if (out_size < sizeof(SunwardServicesApiV1)) return SUNWARD_INVALID_ARGUMENT;
    const SunwardServicesApiV1 table{{sizeof(SunwardServicesApiV1), 1, 0, 0},
        register_service_v2, call_service_v2};
    std::memcpy(out, &table, sizeof(table));
    return SUNWARD_OK;
}

void reset_input_snapshot() {
    std::lock_guard<std::mutex> lock(input_mutex);
    latest_input = {};
    input_publications=0;
    last_input_ms=0;
    input_available_seen=false;
    source_samples=0;source_observed_ms=0;source_available=false;
    frame_context={};previous_frame_sample=0;
}

void begin_frame_context(uint64_t frame,double dt){
    std::lock_guard<std::mutex> lock(input_mutex);
    frame_context={};
    frame_context.size=sizeof(frame_context);frame_context.version=1;
    frame_context.phase=SUNWARD_FRAME_BEGIN;frame_context.frame=frame;
    frame_context.captured_monotonic_ms=GetTickCount64();frame_context.delta_seconds=dt;
    fill_input_health_locked(frame_context.input_health,frame_context.captured_monotonic_ms);
    if(frame_context.input_health.flags&SUNWARD_INPUT_HEALTH_AVAILABLE){
        frame_context.input=latest_input; // normalized at publication
        if(source_samples!=previous_frame_sample)frame_context.flags|=SUNWARD_FRAME_NEW_INPUT_SAMPLE;
    }else{
        frame_context.input.size=sizeof(frame_context.input);
        frame_context.input.version=1;
    }
    previous_frame_sample=source_samples;
}
void end_frame_context() noexcept {frame_context.phase=SUNWARD_FRAME_END;}
void clear_frame_context() noexcept {frame_context={};}
const SunwardFrameContextV1& current_frame_context() noexcept{return frame_context;}

void input_health(SunwardHookStatsV3& stats,SunwardInputHealthV1* detail) {
    std::lock_guard<std::mutex> lock(input_mutex);
    if(detail)fill_input_health_locked(*detail,GetTickCount64());
    stats.input_publications=input_publications;
    if(input_publications){
        stats.session_flags|=SUNWARD_SESSION_INPUT_OBSERVED;
        const auto now=GetTickCount64();
        stats.last_input_age_ms=now>=last_input_ms?now-last_input_ms:0;
        if(latest_input.available)stats.session_flags|=SUNWARD_SESSION_INPUT_AVAILABLE;
    }
}

int32_t __cdecl get_input_snapshot(void* context, SunwardInputSnapshotV1* out, uint32_t out_size) {
    auto* module = module_from(context);
    if (!module) return SUNWARD_NOT_READY;
    if (owner.load(std::memory_order_acquire) != GetCurrentThreadId())
        return SUNWARD_WRONG_THREAD;
    if (!out || out_size < sizeof(SunwardInputSnapshotV1))
        return SUNWARD_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(input_mutex);
    if (!latest_input.available) return SUNWARD_NOT_READY;
    *out = latest_input;
    return SUNWARD_OK;
}

void dispatch_tasks(uint32_t limit) {
    for (uint32_t i = 0; i < limit; ++i) {
        Task task{};
        if (!pop_task(task)) break;
        if (!task.module || !task.module->active.load(std::memory_order_acquire))
            continue;
        auto began = Clock::now();
        CallbackScope scope(task.module);
        bool failed = false;
        try {
            task.callback(task.context);
        } catch (...) {
            failed = true;
            task_errors.fetch_add(1, std::memory_order_relaxed);
            callback_errors.fetch_add(1, std::memory_order_relaxed);
            auto& record = registry().records[task.module->index];
            record.state = SUNWARD_MODULE_TICK_DISABLED;
            task.module->tick = nullptr;
            log::record(record, L"scheduled task failed with C++ exception");
            remove_module_resources(task.module);
        }
        const auto elapsed = elapsed_us(began);
        auto& metrics = registry().module_metrics[task.module->index];
        ++metrics.task_calls;
        metrics.task_total_us += elapsed;
        metrics.task_max_us = std::max(metrics.task_max_us, elapsed);
        if (!failed) tasks_executed.fetch_add(1, std::memory_order_relaxed);
    }
}

void remove_module_resources(Module* module) {
    if (!module) return;
    module->active.store(false, std::memory_order_release);
    extensions::revoke(module);
    auto& reg = registry();
    {
        std::lock_guard<std::mutex> lock(reg.service_mutex);
        reg.services.erase(std::remove_if(reg.services.begin(), reg.services.end(),
            [&](const Service& service) { return service.provider == module; }), reg.services.end());
    }
    {
        std::lock_guard<std::mutex> lock(reg.task_mutex);
        size_t write = 0;
        for (size_t read = 0; read < SUNWARD_TASK_QUEUE_CAPACITY; ++read) {
            if (reg.tasks[read].callback && reg.tasks[read].module != module) {
                if (write != read) reg.tasks[write] = reg.tasks[read];
                ++write;
            }
        }
        for (size_t i = write; i < SUNWARD_TASK_QUEUE_CAPACITY; ++i) reg.tasks[i] = {};
        reg.task_count = write;
        if (module->pending_tasks != 0) {
            module->pending_tasks = 0;
            --reg.pending_modules;
        }
    }
}

int32_t publish_input_snapshot(const SunwardInputSnapshotV1* snapshot) {
    if (!snapshot || snapshot->size < sizeof(SunwardInputSnapshotV1) || snapshot->version != 1
        || snapshot->key_count > 64 || snapshot->connected_pads > 4)
        return SUNWARD_INVALID_ARGUMENT;
    bool first_available=false;
    {
        std::lock_guard<std::mutex> lock(input_mutex);
        const bool new_source=snapshot->available&&
            (!source_available||snapshot->timestamp_us!=latest_input.timestamp_us);
        latest_input = *snapshot;
        // Future publishers may append fields. The V1 reader receives only this
        // known prefix, so its reported size must describe the bytes we copy.
        latest_input.size = sizeof(latest_input);
        latest_input.available=latest_input.available?1u:0u;
        latest_input.reserved=0;
        if(!latest_input.available){
            latest_input.connected_pads=0;latest_input.key_count=0;latest_input.timestamp_us=0;
        }
        for(uint32_t i=latest_input.connected_pads;i<4;++i)latest_input.pads[i]={};
        for(uint32_t i=latest_input.key_count;i<64;++i)latest_input.keys[i]={};
        if(owner.load(std::memory_order_acquire)){
            ++input_publications;
            last_input_ms=GetTickCount64();
            if(new_source){++source_samples;source_observed_ms=last_input_ms;}
            source_available=latest_input.available!=0;
            first_available=latest_input.available&&!input_available_seen;
            input_available_seen=input_available_seen||latest_input.available!=0;
        }
    }
    if(first_available)log::message(L"Session health: first available input snapshot received");
    return SUNWARD_OK;
}
}

extern "C" int32_t __cdecl SunwardHookPublishInput(const SunwardInputSnapshotV1* snapshot) {
    return sunward::host::publish_input_snapshot(snapshot);
}
