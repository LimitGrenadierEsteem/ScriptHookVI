#pragma once
#include <sunward/sdk/host.h>
#include <sunward_extensions.h>
#include <string_view>
#include <algorithm>
namespace sunward::sdk {
// Borrowed output writer valid only during the command callback.
class CommandReply final {
public:
    CommandReply(const CommandReply&)=delete;
    CommandReply& operator=(const CommandReply&)=delete;
    int32_t set(std::wstring_view text) noexcept {
        if(!output_||!capacity_)return SUNWARD_INVALID_ARGUMENT;
        output_[0]=0;
        if(text.size()>=capacity_||text.find(L'\0')!=text.npos)return SUNWARD_INVALID_ARGUMENT;
        std::copy(text.begin(),text.end(),output_);
        output_[text.size()]=0;
        return SUNWARD_OK;
    }
private:
    friend class Console;
    CommandReply(wchar_t* output,uint32_t capacity) noexcept:output_(output),capacity_(capacity){}
    wchar_t* output_;uint32_t capacity_;
};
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
        const auto result=host_.extension(SUNWARD_CAP_CONSOLE_COMMANDS,SUNWARD_CONSOLE_API_NAME,
            1,0,table,&SunwardConsoleApiV1::register_command);
        if(result!=SUNWARD_OK)return result;
        try{return table.register_command(host_.module_context(),name,description,callback,context);}
        catch(...){return SUNWARD_INTERNAL_ERROR;}
    }
    // Bind int32_t T::command(std::wstring_view,CommandReply&).
    template<auto Method,class T>
    int32_t register_command(const wchar_t* name,const wchar_t* description,T& instance) const noexcept {
        return register_command(name,description,&dispatch<Method,T>,&instance);
    }
private:
    template<auto Method,class T>
    static int32_t __cdecl dispatch(void* context,const wchar_t* args,wchar_t* output,uint32_t cap){
        if(!context||!args||!output||!cap)return SUNWARD_INVALID_ARGUMENT;
        output[0]=0;
        if(cap>SUNWARD_CONSOLE_REPLY_CAPACITY)return SUNWARD_INVALID_ARGUMENT;
        size_t length=0;
        while(length<SUNWARD_CONSOLE_ARGUMENT_CAPACITY&&args[length])++length;
        if(length==SUNWARD_CONSOLE_ARGUMENT_CAPACITY)return SUNWARD_INVALID_ARGUMENT;
        CommandReply reply(output,cap);
        const auto result=(static_cast<T*>(context)->*Method)(std::wstring_view(args,length),reply);
        if(result!=SUNWARD_OK)output[0]=0;
        return result;
    }
    Host host_;
};
}
