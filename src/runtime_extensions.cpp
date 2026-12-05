#include "runtime_extensions.h"
#include <sunward/sdk/host.h>
#include <algorithm>
#include <array>
#include <cwchar>
#include <deque>
namespace sunward::host::extensions {
namespace {
constexpr size_t per_module_limit=8,queue_limit=32,commands_per_frame=4;
struct Subscription{Module* module;uint32_t mask;SunwardRuntimeEventFn fn;void* context;};
struct Command{Module* module;std::wstring name,description;SunwardConsoleCommandFn fn;void* context;};
struct Pending{std::wstring name,args;};
struct State{
    std::vector<Subscription> subscriptions; // owner only
    uint32_t input=SUNWARD_INPUT_NOT_OBSERVED;
    bool started=false;
    std::mutex mutex; // UI exchanges only names/arguments/replies under this lock
    std::vector<Command> commands;
    std::deque<Pending> pending;
    std::deque<std::wstring> replies;
};
State& state(){static auto* s=new State;return *s;}
bool active(Module* m){return m&&m->active.load(std::memory_order_acquire)&&m->phase==ModulePhase::Active;}
void fault(Module* m,const wchar_t* message){
    m->tick=nullptr;
    auto& record=registry().records[m->index];
    record.state=SUNWARD_MODULE_TICK_DISABLED;
    callback_errors.fetch_add(1,std::memory_order_relaxed);
    remove_module_resources(m);
    log::record(record,message);
}
std::wstring normalize(std::wstring_view name){
    if(name.empty()||name.size()>63)return {};
    std::wstring result;
    result.reserve(name.size());
    bool segment_start=true,has_dot=false;
    for(wchar_t c:name){
        if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';
        if(c==L'.'){
            if(segment_start)return {};
            segment_start=true;has_dot=true;
        }else{
            const bool alpha=c>=L'a'&&c<=L'z';
            const bool number=c>=L'0'&&c<=L'9';
            if(segment_start?!alpha:!(alpha||number||c==L'_'||c==L'-'))return {};
            segment_start=false;
        }
        result.push_back(c);
    }
    return has_dot&&!segment_start?result:std::wstring{};
}
std::wstring clean(std::wstring value){
    for(auto& c:value)if(c<32||c==127||c==0x2028||c==0x2029)c=L' ';
    return value;
}
void reply(std::wstring line){
    auto& s=state();
    std::lock_guard<std::mutex> lock(s.mutex);
    if(s.replies.size()>=queue_limit)s.replies.pop_front();
    s.replies.push_back(std::move(line));
}
uint32_t read_input_state(){
    SunwardHookStatsV3 stats{};input_health(stats);
    if(!(stats.session_flags&SUNWARD_SESSION_INPUT_OBSERVED))return SUNWARD_INPUT_NOT_OBSERVED;
    return (stats.session_flags&SUNWARD_SESSION_INPUT_AVAILABLE)?SUNWARD_INPUT_AVAILABLE:SUNWARD_INPUT_UNAVAILABLE;
}
void emit(uint32_t kind,uint64_t frame,double seconds){
    auto& s=state();
    // Faults revoke subscriptions; iterate a bounded snapshot rather than
    // invalidated vector iterators. Module ownership survives this dispatch.
    std::array<Subscription,SUNWARD_RUNTIME_SUBSCRIPTION_LIMIT> entries{};
    const auto n=s.subscriptions.size();
    std::copy(s.subscriptions.begin(),s.subscriptions.end(),entries.begin());
    const SunwardRuntimeEventV1 event{sizeof(SunwardRuntimeEventV1),1,kind,s.input,frame,GetTickCount64(),seconds};
    for(size_t i=0;i<n;++i){
        const auto& sub=entries[i];
        if(!(sub.mask&kind)||!active(sub.module))continue;
        CallbackScope scope(sub.module);
        try{sub.fn(sub.context,&event);}
        catch(...){fault(sub.module,L"runtime event callback disabled after C++ exception");}
    }
}
}
int32_t subscribe(Module* module,uint32_t mask,SunwardRuntimeEventFn fn,void* context){
    if(!mask||(mask&~SUNWARD_RUNTIME_EVENT_MASK)||!fn)return SUNWARD_INVALID_ARGUMENT;
    try{
        auto& subs=state().subscriptions;
        if(subs.size()>=SUNWARD_RUNTIME_SUBSCRIPTION_LIMIT)return SUNWARD_BUSY;
        size_t owned=0;
        for(const auto& item:subs)if(item.module==module){
            ++owned;
            if(item.fn==fn&&item.context==context)return SUNWARD_BUSY;
        }
        if(owned>=per_module_limit)return SUNWARD_BUSY;
        subs.push_back({module,mask,fn,context});return SUNWARD_OK;
    }catch(...){return SUNWARD_INTERNAL_ERROR;}
}
int32_t register_command(Module* module,const wchar_t* raw,const wchar_t* description,
    SunwardConsoleCommandFn fn,void* context){
    if(!raw||!description||!fn)return SUNWARD_INVALID_ARGUMENT;
    const auto n=wcsnlen_s(raw,64),d=wcsnlen_s(description,128);
    if(!n||n>=64||d>=128)return SUNWARD_INVALID_ARGUMENT;
    try{
        auto name=normalize(std::wstring_view(raw,n));
        if(name.empty())return SUNWARD_INVALID_ARGUMENT;
        auto& s=state();std::lock_guard<std::mutex> lock(s.mutex);
        if(s.commands.size()>=SUNWARD_CONSOLE_COMMAND_LIMIT)return SUNWARD_BUSY;
        size_t owned=0;
        for(const auto& item:s.commands){
            if(item.name==name)return SUNWARD_BUSY;
            if(item.module==module)++owned;
        }
        if(owned>=per_module_limit)return SUNWARD_BUSY;
        s.commands.push_back({module,std::move(name),clean(std::wstring(description,d)),fn,context});
        return SUNWARD_OK;
    }catch(...){return SUNWARD_INTERNAL_ERROR;}
}
void revoke(Module* module) noexcept{
    try{
        auto& s=state();
        s.subscriptions.erase(std::remove_if(s.subscriptions.begin(),s.subscriptions.end(),
            [&](const auto& item){return item.module==module;}),s.subscriptions.end());
        std::lock_guard<std::mutex> lock(s.mutex);
        s.commands.erase(std::remove_if(s.commands.begin(),s.commands.end(),
            [&](const auto& item){return item.module==module;}),s.commands.end());
        // Pending names are resolved again at dispatch, never retain a plugin pointer.
    }catch(...){}
}
void reset() noexcept{
    try{
        auto& s=state();s.subscriptions.clear();s.input=SUNWARD_INPUT_NOT_OBSERVED;s.started=false;
        std::lock_guard<std::mutex> lock(s.mutex);s.commands.clear();s.pending.clear();s.replies.clear();
    }catch(...){}
}
void frame(uint64_t index,double dt) noexcept{
    try{
        auto& s=state();
        if(s.subscriptions.empty())return;
        const auto& context=current_frame_context();
        const auto previous=s.input;
        s.input=!(context.input_health.flags&SUNWARD_INPUT_HEALTH_PUBLISHED)?
            SUNWARD_INPUT_NOT_OBSERVED:(context.input_health.flags&SUNWARD_INPUT_HEALTH_AVAILABLE)?
            SUNWARD_INPUT_AVAILABLE:SUNWARD_INPUT_UNAVAILABLE;
        if(!s.started){s.started=true;emit(SUNWARD_EVENT_SESSION_STARTED,index,0);}
        if(s.input!=previous)emit(SUNWARD_EVENT_INPUT_CHANGED,index,0);
        if(context.flags&SUNWARD_FRAME_NEW_INPUT_SAMPLE)emit(SUNWARD_EVENT_INPUT_SAMPLE,index,0);
        emit(SUNWARD_EVENT_FRAME_BEGIN,index,dt);
    }catch(...){}
}
void frame_end(uint64_t index,double dt) noexcept{
    try{if(!state().subscriptions.empty())emit(SUNWARD_EVENT_FRAME_END,index,dt);}
    catch(...){}
}
void stopping() noexcept{
    try{
        auto& s=state();
        if(!s.subscriptions.empty()){
            s.input=read_input_state();
            emit(SUNWARD_EVENT_SESSION_STOPPING,ticks.load(std::memory_order_relaxed),0);
        }
    }catch(...){}
}
std::vector<std::pair<std::wstring,std::wstring>> commands() noexcept{
    try{
        auto& s=state();std::lock_guard<std::mutex> lock(s.mutex);
        std::vector<std::pair<std::wstring,std::wstring>> result;
        result.reserve(s.commands.size());
        for(const auto& item:s.commands)result.emplace_back(item.name,item.description);
        return result;
    }catch(...){return {};}
}
int32_t submit(std::wstring_view line) noexcept{
    try{
        if(line.size()>=SUNWARD_CONSOLE_ARGUMENT_CAPACITY)return SUNWARD_INVALID_ARGUMENT;
        const auto first=line.find_first_not_of(L" \t\r\n");
        if(first==line.npos)return SUNWARD_NOT_READY;
        auto end=line.find_first_of(L" \t\r\n",first);
        if(end==line.npos)end=line.size();
        auto name=normalize(line.substr(first,end-first));
        if(name.empty())return SUNWARD_NOT_READY;
        const auto args_start=line.find_first_not_of(L" \t\r\n",end);
        auto& s=state();std::lock_guard<std::mutex> lock(s.mutex);
        if(std::none_of(s.commands.begin(),s.commands.end(),[&](const auto& item){return item.name==name;}))
            return SUNWARD_NOT_READY;
        if(s.pending.size()>=queue_limit)return SUNWARD_BUSY;
        s.pending.push_back({std::move(name),args_start==line.npos?std::wstring{}:std::wstring(line.substr(args_start))});
        return SUNWARD_OK;
    }catch(...){return SUNWARD_INTERNAL_ERROR;}
}
void dispatch_commands() noexcept{
    try{
        auto& s=state();
        for(size_t i=0;i<commands_per_frame;++i){
            Pending pending;
            Module* module=nullptr;SunwardConsoleCommandFn fn=nullptr;void* context=nullptr;
            {
                std::unique_lock<std::mutex> lock(s.mutex,std::try_to_lock);
                if(!lock.owns_lock()||s.pending.empty())return;
                pending=std::move(s.pending.front());s.pending.pop_front();
                for(const auto& item:s.commands)if(item.name==pending.name){
                    module=item.module;fn=item.fn;context=item.context;break;
                }
            }
            if(!fn||!active(module)){reply(pending.name+L": cancelled (plugin unavailable)");continue;}
            wchar_t output[SUNWARD_CONSOLE_REPLY_CAPACITY]{};
            int32_t result=SUNWARD_INTERNAL_ERROR;
            {
                CallbackScope scope(module);
                try{result=fn(context,pending.args.c_str(),output,_countof(output));}
                catch(...){fault(module,L"console command disabled after C++ exception");}
            }
            output[_countof(output)-1]=0;
            auto line=pending.name+L": "+sdk::status_text(result);
            if(result==SUNWARD_OK&&output[0])line+=L" | "+clean(output);
            reply(std::move(line));
        }
    }catch(...){}
}
std::vector<std::wstring> take_replies() noexcept{
    try{
        auto& s=state();std::lock_guard<std::mutex> lock(s.mutex);
        std::vector<std::wstring> out;out.reserve(s.replies.size());
        while(!s.replies.empty()){out.push_back(std::move(s.replies.front()));s.replies.pop_front();}
        return out;
    }catch(...){return {};}
}
}
