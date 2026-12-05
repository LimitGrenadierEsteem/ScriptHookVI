#include <sunward/sdk/sdk.h>
#include <iostream>
#include <cstring>
using namespace sunward::sdk;
namespace {
struct Request { int32_t value; };
struct Reply { int32_t value; };
int context=42,calls=0;
uint32_t mode=0;
SunwardServiceFn provider=nullptr;
void* provider_context=nullptr;
int32_t handle(void* ctx,const Request& in,Reply& out) {
    if(ctx!=&context||in.value<0||in.value==INT32_MAX)return SUNWARD_INVALID_ARGUMENT;
    out.value=in.value+1;return SUNWARD_OK;
}
int32_t __cdecl publish(void*,const wchar_t*,SunwardServiceVersionV2 version,
    SunwardServiceFn fn,void* data){
    if(version.major!=1||version.minor!=2)return SUNWARD_INVALID_ARGUMENT;
    provider=fn;provider_context=data;return SUNWARD_OK;
}
int32_t __cdecl call(void*,const wchar_t*,uint32_t,uint32_t,const void* request,
    uint32_t request_size,void* reply,uint32_t reply_size,SunwardServiceVersionV2* actual){
    ++calls;
    if(mode==3){*actual={2,0};return SUNWARD_OK;}
    if(mode==4){std::memset(reply,0xff,reply_size);return SUNWARD_IO_ERROR;}
    if(!provider)return SUNWARD_NOT_READY;
    *actual={1,2};
    return provider(provider_context,request,request_size,reply,reply_size);
}
int32_t __cdecl query(void*,const wchar_t*,uint32_t,uint32_t,void* output,uint32_t size){
    if(size!=sizeof(SunwardServicesApiV1))return SUNWARD_INVALID_ARGUMENT;
    SunwardServicesApiV1 t{{sizeof(t),1,0,0},publish,call};
    if(mode==1)t.header.size=4;
    if(mode==2)t.call_service=nullptr;
    std::memcpy(output,&t,sizeof(t));return SUNWARD_OK;
}
#define CHECK(x) do { if(!(x)){std::cerr<<"FAIL " #x "\n";return 1;} }while(0)
}
int main(){
    static_assert(service_payload_v<Request> && !service_payload_v<void*>);
    SunwardScriptHostV1 api{};api.size=sizeof(api);api.abi=SUNWARD_SCRIPT_ABI;
    api.query_api=query;api.capabilities=SUNWARD_CAP_EXTENSIONS|SUNWARD_CAP_SERVICES_V2;
    Services services{Host(&api)};
    Reply out{99};SunwardServiceVersionV2 actual{9,9};
    api.capabilities=SUNWARD_CAP_EXTENSIONS;
    CHECK(services.call(L"x",{1,0},Request{41},out,&actual)==SUNWARD_UNSUPPORTED);
    CHECK(out.value==0&&actual.major==0&&calls==0);
    api.capabilities|=SUNWARD_CAP_SERVICES_V2;
    for(uint32_t invalid:{1u,2u}){
        mode=invalid;
        CHECK(services.call(L"x",{1,0},Request{41},out)==SUNWARD_UNSUPPORTED);
    }
    mode=0;
    const auto published=services.publish<Request,Reply,handle>(L"x",{1,2},&context);
    CHECK(published==SUNWARD_OK&&provider);
    CHECK(services.call(L"x",{1,1},Request{41},out,&actual)==SUNWARD_OK);
    CHECK(out.value==42&&actual.major==1&&actual.minor==2);
    CHECK(services.call(L"x",{1,0},Request{-1},out,&actual)==SUNWARD_INVALID_ARGUMENT);
    CHECK(out.value==0&&actual.major==0);
    mode=3;
    CHECK(services.call(L"x",{1,0},Request{41},out,&actual)==SUNWARD_UNSUPPORTED);
    CHECK(out.value==0&&actual.major==0);
    mode=4;
    CHECK(services.call(L"x",{1,0},Request{41},out,&actual)==SUNWARD_IO_ERROR);
    CHECK(out.value==0&&actual.major==0);
    unsigned char request[sizeof(Request)+1]{},reply[sizeof(Reply)+2]{};
    Request in{41};std::memcpy(request+1,&in,sizeof(in));
    CHECK(provider(provider_context,request+1,sizeof(in),reply+1,sizeof(Reply))==SUNWARD_OK);
    std::memcpy(&out,reply+1,sizeof(out));CHECK(out.value==42);
    CHECK(reply[0]==0&&reply[sizeof(reply)-1]==0);
    CHECK(provider(provider_context,request+1,1,reply+1,sizeof(Reply))==SUNWARD_INVALID_ARGUMENT);
    std::cout<<"Typed service negotiation, bounded payloads, errors and unaligned buffers PASS\n";
    return 0;
}
