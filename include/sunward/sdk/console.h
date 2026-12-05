#pragma once
#include <sunward/sdk/host.h>
#include <sunward_extensions.h>
namespace sunward::sdk {
class Console final {
public:
    explicit Console(Host host) noexcept : host_(host) {}
    int32_t register_command(const wchar_t* name,const wchar_t* description,
        SunwardConsoleCommandFn callback,void* context=nullptr) const noexcept {
        const auto ready=host_.status();
        if(ready!=SUNWARD_OK)return ready;
        if(!host_.supports(SUNWARD_CAP_CONSOLE_COMMANDS))return SUNWARD_UNSUPPORTED;
        if(!name||!description||!callback)return SUNWARD_INVALID_ARGUMENT;
        SunwardConsoleApiV1 table{};
        const auto result=host_.query_api(SUNWARD_CONSOLE_API_NAME,1,0,table);
        if(result!=SUNWARD_OK)return result;
        if(table.header.size<sizeof(table)||table.header.major!=1||!table.register_command)
            return SUNWARD_UNSUPPORTED;
        try{return table.register_command(host_.module_context(),name,description,callback,context);}
        catch(...){return SUNWARD_INTERNAL_ERROR;}
    }
private:
    Host host_;
};
}
