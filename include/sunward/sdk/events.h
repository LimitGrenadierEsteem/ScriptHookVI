#pragma once
#include <sunward/sdk/host.h>
#include <sunward_extensions.h>
namespace sunward::sdk {
class Events final {
public:
    explicit Events(Host host) noexcept : host_(host) {}
    int32_t subscribe(uint32_t mask, SunwardRuntimeEventFn callback,
        void* context=nullptr) const noexcept {
        const auto ready=host_.status();
        if(ready!=SUNWARD_OK)return ready;
        if(!host_.supports(SUNWARD_CAP_RUNTIME_EVENTS))return SUNWARD_UNSUPPORTED;
        if(!mask||(mask&~SUNWARD_RUNTIME_EVENT_MASK)||!callback)return SUNWARD_INVALID_ARGUMENT;
        SunwardRuntimeEventsApiV1 table{};
        const uint32_t minimum=(mask&~SUNWARD_RUNTIME_EVENT_MASK_V1)?1u:0u;
        const auto result=host_.extension(SUNWARD_CAP_RUNTIME_EVENTS,SUNWARD_RUNTIME_EVENTS_API_NAME,
            1,minimum,table,&SunwardRuntimeEventsApiV1::subscribe);
        if(result!=SUNWARD_OK)return result;
        try{return table.subscribe(host_.module_context(),mask,callback,context);}
        catch(...){return SUNWARD_INTERNAL_ERROR;}
    }
    // Bind void T::on_event(const SunwardRuntimeEventV1&) without a manual thunk.
    // The host owns the subscription; instance must outlive the subscription.
    template<auto Method,class T>
    int32_t subscribe(uint32_t mask,T& instance) const noexcept {
        return subscribe(mask,&dispatch<Method,T>,&instance);
    }
private:
    template<auto Method,class T>
    static void __cdecl dispatch(void* context,const SunwardRuntimeEventV1* event){
        if(!context||!event||event->size<sizeof(*event)||event->version!=1)return;
        const auto kind=event->kind;
        if(!kind||(kind&~SUNWARD_RUNTIME_EVENT_MASK)||(kind&(kind-1)))return;
        (static_cast<T*>(context)->*Method)(*event);
    }
    Host host_;
};
}
