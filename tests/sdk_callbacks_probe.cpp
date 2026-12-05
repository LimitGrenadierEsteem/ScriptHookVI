#include <sunward/sdk/sdk.h>
#include <iostream>
#include <cstring>
#include <cwchar>
#include <stdexcept>
using namespace sunward::sdk;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL line "<<__LINE__<<": " #x "\n";return 1;}}while(0)
namespace {
uint32_t mode=0,queries=0;
SunwardRuntimeEventFn event_cb=nullptr;void* event_ctx=nullptr;
SunwardConsoleCommandFn command_cb=nullptr;void* command_ctx=nullptr;
SunwardTaskFn task_cb=nullptr;void* task_ctx=nullptr;
int32_t __cdecl subscribe(void*,uint32_t,SunwardRuntimeEventFn cb,void* context){
    event_cb=cb;event_ctx=context;return SUNWARD_OK;
}
int32_t __cdecl command(void*,const wchar_t*,const wchar_t*,SunwardConsoleCommandFn cb,void* context){
    command_cb=cb;command_ctx=context;return SUNWARD_OK;
}
int32_t __cdecl queue(void*,SunwardTaskFn cb,void* context,uint32_t priority){
    if(priority!=3)return SUNWARD_INVALID_ARGUMENT;
    task_cb=cb;task_ctx=context;return SUNWARD_OK;
}
int32_t __cdecl query(void*,const wchar_t* name,uint32_t major,uint32_t minor,void* out,uint32_t size){
    ++queries;
    if(major!=1)return SUNWARD_UNSUPPORTED;
    if(std::wcscmp(name,SUNWARD_RUNTIME_EVENTS_API_NAME)==0&&size==sizeof(SunwardRuntimeEventsApiV1)){
        SunwardRuntimeEventsApiV1 t{{sizeof(t),1,1,0},subscribe};
        if(mode==1)t.header.size=4;
        if(mode==2)t.header.major=2;
        if(mode==3)t.header.minor=0;
        if(mode==4)t.subscribe=nullptr;
        std::memcpy(out,&t,size);
        if(mode==5)return SUNWARD_BUSY;
        return minor>1?SUNWARD_UNSUPPORTED:SUNWARD_OK;
    }
    if(std::wcscmp(name,SUNWARD_CONSOLE_API_NAME)==0&&size==sizeof(SunwardConsoleApiV1)){
        SunwardConsoleApiV1 t{{sizeof(t),1,0,0},command};
        std::memcpy(out,&t,size);return SUNWARD_OK;
    }
    return SUNWARD_UNSUPPORTED;
}
struct Example {
    uint32_t events=0,tasks=0;
    void on_event(const SunwardRuntimeEventV1& event){if(event.kind==SUNWARD_EVENT_FRAME_END)++events;}
    void task(){++tasks;}
    int32_t echo(std::wstring_view args,CommandReply& reply){return reply.set(args);}
    int32_t fail(std::wstring_view,CommandReply& reply){reply.set(L"not a successful reply");return SUNWARD_BUSY;}
    int32_t fault(std::wstring_view,CommandReply&){throw 7;}
};
}
int main(){
    SunwardScriptHostV1 api{};api.size=sizeof(api);api.abi=SUNWARD_SCRIPT_ABI;
    api.capabilities=SUNWARD_CAP_EXTENSIONS|SUNWARD_CAP_RUNTIME_EVENTS|SUNWARD_CAP_CONSOLE_COMMANDS|SUNWARD_CAP_TASK_QUEUE;
    api.query_api=query;api.enqueue_task=queue;
    Host host(&api);Example plugin;
    for(uint32_t m=1;m<=5;++m){
        mode=m;
        SunwardRuntimeEventsApiV1 table{};
        table.header.size=99;
        const auto code=host.extension(SUNWARD_CAP_RUNTIME_EVENTS,SUNWARD_RUNTIME_EVENTS_API_NAME,1,1,table,
            &SunwardRuntimeEventsApiV1::subscribe);
        CHECK(code==(m==5?SUNWARD_BUSY:SUNWARD_UNSUPPORTED)&&table.header.size==0&&!table.subscribe);
    }
    mode=0;
    CHECK(Events(host).subscribe<&Example::on_event>(SUNWARD_EVENT_FRAME_END,plugin)==SUNWARD_OK);
    CHECK(event_cb&&event_ctx==&plugin);
    SunwardRuntimeEventV1 event{sizeof(event),1,SUNWARD_EVENT_FRAME_END,0,2,3,0.01};
    event_cb(event_ctx,&event);CHECK(plugin.events==1);
    event.size=4;event_cb(event_ctx,&event);CHECK(plugin.events==1);
    event.size=sizeof(event);event.kind=SUNWARD_EVENT_FRAME_END|SUNWARD_EVENT_FRAME_BEGIN;
    event_cb(event_ctx,&event);CHECK(plugin.events==1);
    CHECK(host.enqueue<&Example::task>(plugin,3)==SUNWARD_OK);
    CHECK(task_cb&&task_ctx==&plugin);task_cb(task_ctx);CHECK(plugin.tasks==1);
    Console console(host);
    CHECK(console.register_command<&Example::echo>(L"example.echo",L"Echo",plugin)==SUNWARD_OK);
    wchar_t buffer[8]{};
    CHECK(command_cb(command_ctx,L"hello",buffer,8)==SUNWARD_OK&&std::wstring(buffer)==L"hello");
    CHECK(command_cb(command_ctx,L"too long",buffer,8)==SUNWARD_INVALID_ARGUMENT&&buffer[0]==0);
    std::wstring oversized(SUNWARD_CONSOLE_ARGUMENT_CAPACITY,L'x');
    CHECK(command_cb(command_ctx,oversized.c_str(),buffer,8)==SUNWARD_INVALID_ARGUMENT&&buffer[0]==0);
    CHECK(console.register_command<&Example::fail>(L"example.fail",L"Fail",plugin)==SUNWARD_OK);
    CHECK(command_cb(command_ctx,L"",buffer,8)==SUNWARD_BUSY&&buffer[0]==0);
    CHECK(console.register_command<&Example::fault>(L"example.fault",L"Fault",plugin)==SUNWARD_OK);
    bool threw=false;try{command_cb(command_ctx,L"",buffer,8);}catch(int v){threw=v==7;}CHECK(threw);
    api.capabilities=SUNWARD_CAP_EXTENSIONS;
    const auto before=queries;
    CHECK(Events(host).subscribe<&Example::on_event>(SUNWARD_EVENT_FRAME_END,plugin)==SUNWARD_UNSUPPORTED);
    CHECK(console.register_command<&Example::echo>(L"example.echo",L"Echo",plugin)==SUNWARD_UNSUPPORTED);
    CHECK(queries==before);
    std::cout<<"Member callbacks, command reply bounds and checked extension negotiation PASS\n";return 0;
}
