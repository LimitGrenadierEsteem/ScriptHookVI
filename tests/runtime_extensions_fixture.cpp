#include <sunward/sdk/sdk.h>
#include <cwchar>
#include <stdexcept>
namespace {
using namespace sunward::sdk;
struct Fixture {
    Host host;
    void event(const SunwardRuntimeEventV1& observed){
        auto& self=*this;
        const auto* e=&observed;
        if(e->size!=sizeof(*e)||e->version!=1)throw std::runtime_error("event ABI");
        bool owner=false;
        if(self.host.is_game_thread(owner)!=SUNWARD_OK||!owner)throw std::runtime_error("thread");
        const Game game(self.host);
        SunwardFrameContextV1 frame{};
        if(e->kind==SUNWARD_EVENT_SESSION_STOPPING){
            if(game.frame(frame)!=SUNWARD_NOT_READY)throw std::runtime_error("stop frame");
        }else{
            if(game.frame(frame)!=SUNWARD_OK||frame.frame!=e->frame)
                throw std::runtime_error("frame context");
            const auto phase=e->kind==SUNWARD_EVENT_FRAME_END?SUNWARD_FRAME_END:SUNWARD_FRAME_BEGIN;
            if(frame.phase!=phase)throw std::runtime_error("frame phase");
            if(frame.input_health.flags&SUNWARD_INPUT_HEALTH_AVAILABLE){
                if(frame.input.connected_pads!=1||frame.input.pads[0].buttons!=SUNWARD_PAD_A
                    ||frame.input.pads[1].buttons!=0||frame.input.keys[1].virtual_key!=0)
                    throw std::runtime_error("bounded frame copy");
                const FrameInput input(frame);
                if(!input.available()||input.buttons(0,SUNWARD_PAD_A)!=InputState::held
                    ||input.buttons(1,SUNWARD_PAD_B)!=InputState::unknown||input.pad(1))
                    throw std::runtime_error("SDK input view");
            }
        }
        switch(e->kind){
        case SUNWARD_EVENT_SESSION_STARTED:self.host.log(L"fixture event: started");break;
        case SUNWARD_EVENT_FRAME_BEGIN:self.host.log(L"fixture event: frame");break;
        case SUNWARD_EVENT_FRAME_END:self.host.log(L"fixture event: end frame");break;
        case SUNWARD_EVENT_INPUT_SAMPLE:
            if(!(frame.flags&SUNWARD_FRAME_NEW_INPUT_SAMPLE))throw std::runtime_error("sample flag");
            self.host.log(L"fixture event: new sample");break;
        case SUNWARD_EVENT_INPUT_CHANGED:
            self.host.log(e->input_state==SUNWARD_INPUT_AVAILABLE?L"fixture event: input available":L"fixture event: input unavailable");break;
        case SUNWARD_EVENT_SESSION_STOPPING:self.host.log(L"fixture event: stopping");break;
        default:throw std::runtime_error("event kind");
        }
    }
    int32_t echo(std::wstring_view args,CommandReply& reply){
        bool owner=false;
        if(host.is_game_thread(owner)!=SUNWARD_OK||!owner)return SUNWARD_WRONG_THREAD;
        return reply.set(args);
    }
    int32_t fail(std::wstring_view,CommandReply&){throw 1;}
    int32_t init(Host api){
        host=api;Events events(host);Console console(host);
        SunwardFrameContextV1 initial{};
        if(Game(host).frame(initial)!=SUNWARD_NOT_READY)return SUNWARD_INTERNAL_ERROR;
        if(events.subscribe<&Fixture::event>(SUNWARD_RUNTIME_EVENT_MASK,*this)!=SUNWARD_OK)return SUNWARD_INTERNAL_ERROR;
        if(events.subscribe<&Fixture::event>(SUNWARD_RUNTIME_EVENT_MASK,*this)!=SUNWARD_BUSY)return SUNWARD_INTERNAL_ERROR;
        if(events.subscribe<&Fixture::event>(64,*this)!=SUNWARD_INVALID_ARGUMENT)return SUNWARD_INTERNAL_ERROR;
        if(console.register_command<&Fixture::echo>(L"help",L"invalid",*this)!=SUNWARD_INVALID_ARGUMENT)return SUNWARD_INTERNAL_ERROR;
        if(console.register_command<&Fixture::echo>(L"fixture.echo",L"Echo a line",*this)!=SUNWARD_OK)return SUNWARD_INTERNAL_ERROR;
        if(console.register_command<&Fixture::echo>(L"FIXTURE.ECHO",L"duplicate",*this)!=SUNWARD_BUSY)return SUNWARD_INTERNAL_ERROR;
        return console.register_command<&Fixture::fail>(L"fixture.fail",L"Fixture fault",*this);
    }
    void shutdown(Host){host=Host{};}
};
}
SUNWARD_SDK_PLUGIN(Fixture,SUNWARD_CAP_RUNTIME_EVENTS|SUNWARD_CAP_CONSOLE_COMMANDS|SUNWARD_CAP_FRAME_CONTEXT)
