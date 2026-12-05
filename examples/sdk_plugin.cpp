#include <sunward/sdk/sdk.h>
#include <algorithm>
#include <iterator>

namespace {
namespace sdk = sunward::sdk;
int module_anchor = 0;
constexpr wchar_t default_greeting[] = L"Hello from Sunward SDK.";
constexpr char defaults[] =
    "; Created beside SunwardSDKExample.asi; existing files are preserved.\r\n"
    "[SDKExample]\r\ngreeting=Hello from Sunward SDK.\r\n";

struct Example {
    sdk::Host host;
    wchar_t greeting[160]{};
    static void __cdecl startup_task(void* context) {
        auto& self = *static_cast<Example*>(context);
        (void)self.host.log(self.greeting);
    }

    int32_t init(sdk::Host api) {
        host = api;
        const auto file = sdk::configuration::File::adjacent(
            &module_anchor, L"SunwardSDKExample.ini");
        std::fill(std::begin(greeting),std::end(greeting),L'\0');
        if(!file.read(L"SDKExample",L"greeting",greeting))
            std::copy(std::begin(default_greeting),std::end(default_greeting),greeting);
        const auto queued = host.enqueue_task(startup_task,this);
        if(queued!=SUNWARD_OK && queued!=SUNWARD_UNSUPPORTED) {
            host=sdk::Host{};
            return queued;
        }
        if(queued==SUNWARD_UNSUPPORTED) startup_task(this); // Older ABI-1 host.
        if(file.create_defaults(defaults)==sdk::configuration::CreateResult::unavailable)
            (void)host.log(L"SDK example loaded; its configuration file could not be created");
        host.log_startup(L"SDK example");
        return SUNWARD_OK;
    }

    void shutdown(sdk::Host) { host = sdk::Host{}; }
};
}
// No Tick export: the example only schedules one startup task.
SUNWARD_SDK_PLUGIN(Example, 0)
