#include <sunward/sdk/sdk.h>

namespace {
struct Example {
    int32_t init(sunward::sdk::Host host) {
        (void)host.log(L"Script Hook VI SDK lifecycle example initialized");
        return SUNWARD_OK;
    }
    void tick(sunward::sdk::Host, double) {}
    void shutdown(sunward::sdk::Host host) {
        (void)host.log(L"Script Hook VI SDK lifecycle example shutdown");
    }
};
}
SUNWARD_SDK_TICK_PLUGIN(Example, 0)
