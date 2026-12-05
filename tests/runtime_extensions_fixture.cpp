#include <sunward/sdk/sdk.h>
#include <cwchar>
#include <stdexcept>
namespace {
using namespace sunward::sdk;
struct Fixture {
    Host host;
    static void __cdecl event(void* ctx,const SunwardRuntimeEventV1* e){
        auto& self=*static_cast<Fixture*>(ctx);
        if(!e||e->size!=sizeof(*e)||e->version!=1)throw std::runtime_error("event ABI");
        bool owner=false;
        if(self.host.is_game_thread(owner)!=SUNWARD_OK||!owner)throw std::runtime_error("thread");
        switch(e->kind){
        case SUNWARD_EVENT_SESSION_STARTED:self.host.log(L"fixture event: started");break;
        case SUNWARD_EVENT_FRAME_BEGIN:self.host.log(L"fixture event: frame");break;
        case SUNWARD_EVENT_INPUT_CHANGED:
            self.host.log(e->input_state==SUNWARD_INPUT_AVAILABLE?L"fixture event: input available":L"fixture event: input unavailable");break;
        case SUNWARD_EVENT_SESSION_STOPPING:self.host.log(L"fixture event: stopping");break;
        default:throw std::runtime_error("event kind");
        }
    }
    static int32_t __cdecl echo(void* ctx,const wchar_t* args,wchar_t* reply,uint32_t cap){
        auto& self=*static_cast<Fixture*>(ctx);
        bool owner=false;
        if(self.host.is_game_thread(owner)!=SUNWARD_OK||!owner)return SUNWARD_WRONG_THREAD;
        if(wcscpy_s(reply,cap,args)!=0)return SUNWARD_INVALID_ARGUMENT;
        return SUNWARD_OK;
    }
    static int32_t __cdecl fail(void*,const wchar_t*,wchar_t*,uint32_t){throw 1;}
    int32_t init(Host api){
        host=api;Events events(host);Console console(host);
        if(events.subscribe(SUNWARD_RUNTIME_EVENT_MASK,event,this)!=SUNWARD_OK)return SUNWARD_INTERNAL_ERROR;
        if(events.subscribe(SUNWARD_RUNTIME_EVENT_MASK,event,this)!=SUNWARD_BUSY)return SUNWARD_INTERNAL_ERROR;
        if(events.subscribe(16,event,this)!=SUNWARD_INVALID_ARGUMENT)return SUNWARD_INTERNAL_ERROR;
        if(console.register_command(L"help",L"invalid",echo,this)!=SUNWARD_INVALID_ARGUMENT)return SUNWARD_INTERNAL_ERROR;
        if(console.register_command(L"fixture.echo",L"Echo a line",echo,this)!=SUNWARD_OK)return SUNWARD_INTERNAL_ERROR;
        if(console.register_command(L"FIXTURE.ECHO",L"duplicate",echo,this)!=SUNWARD_BUSY)return SUNWARD_INTERNAL_ERROR;
        return console.register_command(L"fixture.fail",L"Fixture fault",fail,this);
    }
    void shutdown(Host){host=Host{};}
};
}
SUNWARD_SDK_PLUGIN(Fixture,SUNWARD_CAP_RUNTIME_EVENTS|SUNWARD_CAP_CONSOLE_COMMANDS)
