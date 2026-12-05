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
        const auto result=host_.query_api(SUNWARD_RUNTIME_EVENTS_API_NAME,1,minimum,table);
        if(result!=SUNWARD_OK)return result;
        if(table.header.size<sizeof(table)||table.header.major!=1||table.header.minor<minimum||!table.subscribe)
            return SUNWARD_UNSUPPORTED;
        try{return table.subscribe(host_.module_context(),mask,callback,context);}
        catch(...){return SUNWARD_INTERNAL_ERROR;}
    }
private:
    Host host_;
};
}
