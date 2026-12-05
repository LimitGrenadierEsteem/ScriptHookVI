#include <sunward/sdk/sdk.h>
#include <iostream>
#include <stdexcept>
using namespace sunward::sdk;
namespace {
int starts=0,stops=0,ticks=0;
int32_t start_status=SUNWARD_OK;
bool fail_init=false,fail_tick=false,fail_stop=false;
struct Example {
    int32_t init(Host host) {
        if(!host)throw std::runtime_error("invalid host");
        ++starts;if(fail_init)throw 1;return start_status;
    }
    void tick(Host host,double dt) {
        if(!host || dt!=0.125)throw std::runtime_error("invalid tick");
        ++ticks;if(fail_tick)throw 2;
    }
    void shutdown(Host host) {
        if(!host)throw std::runtime_error("invalid shutdown");
        ++stops;if(fail_stop)throw 3;
    }
};
#define CHECK(x) do { if(!(x)){std::cerr<<"FAIL " #x "\n";return 1;} }while(0)
}
int main(){
    PluginLifecycle<Example,SUNWARD_CAP_TASK_QUEUE> plugin;
    SunwardScriptHostV1 api{};
    api.size=sizeof(api);api.abi=SUNWARD_SCRIPT_ABI;
    CHECK(plugin.initialize(nullptr)==SUNWARD_NOT_READY);
    CHECK(plugin.initialize(&api)==SUNWARD_UNSUPPORTED);
    api.capabilities=SUNWARD_CAP_TASK_QUEUE;
    api.size=offsetof(SunwardScriptHostV1,capabilities);
    CHECK(plugin.initialize(&api)==SUNWARD_UNSUPPORTED);
    api.size=sizeof(api);api.abi++;
    CHECK(plugin.initialize(&api)==SUNWARD_UNSUPPORTED);
    CHECK(starts==0&&!plugin.active());
    api.abi=SUNWARD_SCRIPT_ABI;
    start_status=SUNWARD_IO_ERROR;
    CHECK(plugin.initialize(&api)==SUNWARD_IO_ERROR&&!plugin.active());
    plugin.shutdown();plugin.tick(0.125);CHECK(stops==0&&ticks==0);
    start_status=SUNWARD_OK;
    fail_init=true;
    try{plugin.initialize(&api);CHECK(false);}catch(int v){CHECK(v==1);}
    CHECK(!plugin.active());fail_init=false;
    CHECK(plugin.initialize(&api)==SUNWARD_OK&&plugin.active());
    CHECK(plugin.initialize(&api)==SUNWARD_BUSY);
    plugin.tick(0.125);CHECK(ticks==1);
    fail_tick=true;
    try{plugin.tick(0.125);CHECK(false);}catch(int v){CHECK(v==2);}
    fail_stop=true;
    try{plugin.shutdown();CHECK(false);}catch(int v){CHECK(v==3);}
    CHECK(!plugin.active());fail_stop=false;fail_tick=false;
    plugin.shutdown();CHECK(stops==1);
    CHECK(plugin.initialize(&api)==SUNWARD_OK);
    plugin.shutdown();plugin.shutdown();
    CHECK(starts==4&&stops==2&&!plugin.active());
    CHECK(std::wstring(status_text(SUNWARD_BUSY))==L"BUSY");
    std::cout<<"SDK lifecycle, legacy table gates, repeated init and host fault policy PASS\n";
    return 0;
}
