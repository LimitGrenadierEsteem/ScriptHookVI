#include "game_session.h"
#include "host_internal.h"
#include "game_version.h"

namespace {
std::mutex game_identity_mutex;
SunwardGameIdentityV1 game_identity_snapshot{};
std::mutex game_integration_mutex;
SunwardGameIntegrationV1 game_integration_snapshot{};
bool valid_hex(const char* value,size_t length,size_t maximum) noexcept {
    if(!value)return false;
    size_t n=0;
    while(n<maximum&&value[n]) {
        const unsigned char c=static_cast<unsigned char>(value[n]);
        if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;
        ++n;
    }
    return n>=length&&n<maximum&&value[n]=='\0';
}
}
namespace sunward::host::game_session {
void publish_integration(const SunwardGameIntegrationV1& value) {
    std::lock_guard<std::mutex> lock(game_integration_mutex);
    game_integration_snapshot=value;
}
void publish_identity(SunwardGameIdentityV1 value) {
    std::lock_guard<std::mutex> lock(game_identity_mutex);
    game_identity_snapshot=value;
}
SunwardGameIntegrationV1 integration() {
    std::lock_guard<std::mutex> lock(game_integration_mutex);
    return game_integration_snapshot;
}
}
using namespace sunward::host;
using sunward::host::game_session::publish_integration;

extern "C" int32_t __cdecl SunwardHookGetGameIdentity(SunwardGameIdentityV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(game_identity_mutex);
    *out=game_identity_snapshot;
    return out->size?SUNWARD_OK:SUNWARD_NOT_READY;
}
extern "C" int32_t __cdecl SunwardHookGetGameIntegration(SunwardGameIntegrationV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(game_integration_mutex);
    *out=game_integration_snapshot;
    return out->size?SUNWARD_OK:SUNWARD_NOT_READY;
}
extern "C" int32_t __cdecl SunwardHookGetTitleVersion(SunwardTitleVersionV1* out,uint32_t out_size){
    if(!out||out_size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(game_integration_mutex);
    *out={};
    if(!owner.load(std::memory_order_acquire))return SUNWARD_NOT_READY;
    *out=sunward::game_version::running_title(game_integration_snapshot);
    return SUNWARD_OK;
}
extern "C" int32_t __cdecl SunwardHookConfigureGameIntegration(const SunwardGameIntegrationV1* info){
    Gate gate;
    if(!gate.acquired||owner.load(std::memory_order_acquire)
        ||quarantined.load(std::memory_order_acquire))return SUNWARD_BUSY;
    if(!info){publish_integration({});return SUNWARD_OK;}
    if(info->size<sizeof(*info)||info->version!=SUNWARD_GAME_INTEGRATION_VERSION)return SUNWARD_INVALID_ARGUMENT;
    const uint64_t main_sum=static_cast<uint64_t>(info->imports_hle)+info->imports_host
        +info->imports_title+info->imports_missing;
    const uint64_t dependency_sum=static_cast<uint64_t>(info->dependency_imports_hle)
        +info->dependency_imports_host+info->dependency_imports_title
        +info->dependency_imports_missing;
    if(info->machine!=SUNWARD_GAME_MACHINE_X64||!info->image_base||!info->image_size
        ||info->entry_rva>=info->image_size
        ||info->image_base>UINT64_MAX-info->image_size
        ||!(info->flags&SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE)
        ||!valid_hex(info->build_blake3,64,sizeof(info->build_blake3))
        ||((info->flags&SUNWARD_GAME_INTEGRATION_CODEVIEW_PRESENT)
            &&!valid_hex(info->codeview_key,32,sizeof(info->codeview_key)))
        ||info->imports_total!=main_sum||info->dependency_imports_total!=dependency_sum
        ||info->import_modules>4096||info->dependency_modules>4096
        ||info->imports_total>1000000||info->dependency_imports_total>1000000)
        return SUNWARD_INVALID_ARGUMENT;
    auto copy=*info;copy.size=sizeof(copy);
    for(auto& c:copy.build_blake3)if(c>='A'&&c<='F')c=static_cast<char>(c-'A'+'a');
    publish_integration(copy);
    return SUNWARD_OK;
}
