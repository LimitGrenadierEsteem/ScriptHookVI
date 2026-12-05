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
    void startup_task() { (void)host.log(greeting); }

    void on_session(const SunwardRuntimeEventV1&) {
        (void)host.log(L"SDK example: first Hook frame observed");
    }

    int32_t status(std::wstring_view, sdk::CommandReply& reply) {
        const sdk::Game game(host);
        const auto version=game.version();
        const auto frame=game.frame();
        if(!frame)return frame.code;
        const sdk::FrameInput input(frame.value);
        return reply.set(L"Game "+sdk::version_text(version.value.package_version,
            version&&(version.value.flags&SUNWARD_TITLE_PACKAGE_VERSION_KNOWN))
            +L" | Hook frame "+std::to_wstring(frame.value.frame)
            +L" | pad samples "+std::to_wstring(input.pad_count()));
    }

    int32_t init(sdk::Host api) {
        host = api;
        const auto file = sdk::configuration::File::adjacent(
            &module_anchor, L"SunwardSDKExample.ini");
        std::fill(std::begin(greeting),std::end(greeting),L'\0');
        if(!file.read(L"SDKExample",L"greeting",greeting))
            std::copy(std::begin(default_greeting),std::end(default_greeting),greeting);
        if(host.supports(SUNWARD_CAP_RUNTIME_EVENTS)){
            const auto code=sdk::Events(host).subscribe<&Example::on_session>(
                SUNWARD_EVENT_SESSION_STARTED,*this);
            if(code!=SUNWARD_OK){host=sdk::Host{};return code;}
        }
        if(host.supports(SUNWARD_CAP_CONSOLE_COMMANDS|SUNWARD_CAP_FRAME_CONTEXT)){
            const auto code=sdk::Console(host).register_command<&Example::status>(
                L"example.status",L"Read game version and Hook frame",*this);
            if(code!=SUNWARD_OK){host=sdk::Host{};return code;}
        }
        const auto queued = host.enqueue<&Example::startup_task>(*this);
        if(queued!=SUNWARD_OK && queued!=SUNWARD_UNSUPPORTED) {
            host=sdk::Host{};
            return queued;
        }
        if(queued==SUNWARD_UNSUPPORTED) startup_task(); // Older ABI-1 host.
        if(file.create_defaults(defaults)==sdk::configuration::CreateResult::unavailable)
            (void)host.log(L"SDK example loaded; its configuration file could not be created");
        host.log_startup(L"SDK example");
        return SUNWARD_OK;
    }

    void shutdown(sdk::Host) { host = sdk::Host{}; }
};
}
// No Tick export: startup work and optional events/commands use the SDK.
SUNWARD_SDK_PLUGIN(Example, 0)
