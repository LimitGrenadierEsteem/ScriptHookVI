# Sunward SDK 0.4.15 - quickstart

Windows x64, C++17, MSVC 2022 and CMake 3.25+. Use the umbrella header
<sunward/sdk/sdk.h>. The SDK does not require game binaries or a Hook import
library. Optional features require advertised capabilities and a successful
call.

## Build a plugin

Create CMakeLists.txt:

    cmake_minimum_required(VERSION 3.25)
    project(MyPlugin LANGUAGES CXX)
    find_package(SunwardSDK 0.4.15 CONFIG REQUIRED)
    sunward_add_plugin(MyPlugin SOURCES plugin.cpp)

Create plugin.cpp:

    #include <sunward/sdk/sdk.h>
    namespace sdk = sunward::sdk;

    struct MyPlugin {
        sdk::Host host;
        int32_t init(sdk::Host api) {
            host = api;
            host.log_startup(L"MyPlugin");
            return sdk::Console(host).register_command<&MyPlugin::info>(
                L"my.info", L"Show the current Hook frame", *this);
        }
        int32_t info(std::wstring_view, sdk::CommandReply& reply) {
            auto frame = sdk::Game(host).frame();
            if (!frame) return frame.code;
            return reply.set(L"Hook frame " + std::to_wstring(frame.value.frame));
        }
        void shutdown(sdk::Host) { host = sdk::Host{}; }
    };
    SUNWARD_SDK_PLUGIN(MyPlugin, SUNWARD_CAP_CONSOLE_COMMANDS | SUNWARD_CAP_FRAME_CONTEXT)

Configure with your installed SDK prefix:

    cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=C:/dev/SunwardSDK
    cmake --build build --config Release

Copy your own MyPlugin.asi to the game's scripts folder while it is closed.
Open the built-in console with tilde and type my.info. To use Tick, add
void tick(sdk::Host, double) and use SUNWARD_SDK_TICK_PLUGIN instead.

## API by task

| Task | API | Call scope |
|---|---|---|
| Startup logging / version | Host::log_startup, Game::version | active plugin |
| Current Hook frame | Game::frame, FrameInput | owner callback during Tick |
| Events | Events::subscribe | register in Init; dispatch on owner |
| Custom console command | Console::register_command | register in Init; dispatch on owner |
| Deferred work | Host::enqueue | active owner callback |
| Inter-plugin RPC | Services::publish/call | publish in Init; call in active callback |
| Configuration | configuration::File | load/create defaults in Init |
| Session status | Diagnostics::session | read-only owner or joined worker |
| Module status | Diagnostics::modules | read-only owner or joined worker |
| Extension author | Host::extension | active owner callback |

Result<T>::operator bool tests for OK; inspect code before using value.
The frame and diagnostic records own their copied data. Do not retain
borrowed event, argument or reply pointers.

## Input and health

    auto frame = sdk::Game(host).frame();
    if (frame) {
        sdk::FrameInput input(frame.value);
        auto a = input.key_fresh(0x41, 100);
        auto pad = input.buttons_fresh(0, SUNWARD_PAD_A, 100);
    }

    sdk::Diagnostics diagnostics(host);
    auto session = diagnostics.session();
    if (session) {
        auto frame_state = session.value.frame_state();
        auto source_state = session.value.source_state();
    }

Input is held / not_reported / unknown. A full key list may be truncated;
pad indexes are compact sample indexes, not physical device identities.
Age is measured at capture, not physical input latency. Health describes
Hook observations: inactive / waiting / unavailable / live / stale /
unknown. Module lists contain records from one generation; aggregate
counts are independent. BUSY means retry on a subsequent refresh.

## Errors and lifecycle

OK: use the value. UNSUPPORTED: optional feature or ABI table missing;
provide a fallback or refuse initialization if required. NOT_READY:
session/callback/data unavailable. WRONG_THREAD: move work to an allowed
owner callback. BUSY: bounded queue or changing snapshot; retry later.
INVALID_ARGUMENT: correct the request. IO_ERROR: configuration or other
I/O failure. INTERNAL_ERROR: a callback or operation failed.

Construct resources in Init, roll back on failed Init, stop and join
workers in Shutdown. Host revokes registrations and tasks at teardown.
Keep native modules trusted; the SDK is not a memory safety sandbox.

## What game integration means

Game package version is independent of the runtime/outer executable
version. Hook Tick is not a rendered frame or simulation step.
GameInput reports adapter samples, not private gameplay actions.
An installed adapter, resolved import or export symbol is not a callable
private gameplay API. Entity, Player, World, Script VM and native game
events remain unavailable until their contracts are verified.

See sdk.md for complete API contracts, typed services, configuration,
compatibility and integration details.
