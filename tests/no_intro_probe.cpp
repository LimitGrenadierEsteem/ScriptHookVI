#include <sunward_script_hook.h>
#include <windows.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace fs = std::filesystem;
unsigned checks = 0;
std::atomic<unsigned> messages{0};

#define REQUIRE(expr) do { ++checks; if (!(expr)) \
    throw std::runtime_error("NoIntro SDK policy: " #expr); } while (false)

void __cdecl on_log(const wchar_t* text) noexcept {
    if (text && *text) ++messages;
}

void write(const fs::path& file, const std::string& contents) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    stream.close();
    REQUIRE(bool(stream));
}
std::string read(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    REQUIRE(bool(stream));
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

struct Fixture final {
    fs::path root;
    HMODULE module = nullptr;

    explicit Fixture(const fs::path& dll) {
        root = fs::temp_directory_path() / (L"sunward-nointro-sdk-"
            + std::to_wstring(GetCurrentProcessId()) + L"-"
            + std::to_wstring(GetTickCount64()));
        REQUIRE(fs::create_directories(root / L"scripts"));
        const auto copy = root / L"scripts" / L"SunwardNoIntro.asi";
        REQUIRE(fs::copy_file(dll, copy));
        module = LoadLibraryW(copy.c_str());
        REQUIRE(module != nullptr);
    }
    ~Fixture() {
        if (module) FreeLibrary(module);
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    template<class Callback>
    Callback function(const char* export_name) const {
        auto symbol = GetProcAddress(module, export_name);
        REQUIRE(symbol != nullptr);
        return reinterpret_cast<Callback>(symbol);
    }
};

using Abi = std::uint32_t (__cdecl*)();
using Configure = std::uint32_t (__cdecl*)(const wchar_t*);
using ShouldSkip = std::uint32_t (__cdecl*)(
    std::uint32_t, std::uint32_t, std::uint32_t,
    std::uint32_t, std::uint32_t, std::uint32_t);
using Init = std::int32_t (__cdecl*)(const SunwardScriptHostV1*);
using Shutdown = void (__cdecl*)();

void cases(const fs::path& asi) {
    Fixture fixture(asi);
    const auto abi = fixture.function<Abi>("SunwardScriptAbi");
    const auto configure = fixture.function<Configure>("SunwardNoIntroConfigure");
    const auto skip = fixture.function<ShouldSkip>("SunwardNoIntroShouldSkip");
    const auto initialize = fixture.function<Init>("SunwardScriptInit");
    const auto shutdown = fixture.function<Shutdown>("SunwardScriptShutdown");
    const auto file = fixture.root / L"scripts" / L"SunwardNoIntro.ini";
    REQUIRE(abi() == SUNWARD_SCRIPT_ABI);
    REQUIRE(!fs::exists(file));
    REQUIRE(configure(nullptr) == 0);
    REQUIRE(configure(L"relative") == 0);
    REQUIRE(configure(fixture.root.c_str()) == 1); // No signature: observation only.
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 0);

    SunwardScriptHostV1 host{};
    host.size = offsetof(SunwardScriptHostV1, log);
    host.abi = SUNWARD_SCRIPT_ABI;
    host.log = on_log;
    REQUIRE(initialize(&host) == SUNWARD_INVALID_ARGUMENT);
    REQUIRE(!fs::exists(file));
    host.size = sizeof(host);
    host.abi = SUNWARD_SCRIPT_ABI + 1;
    REQUIRE(initialize(&host) == SUNWARD_UNSUPPORTED);
    REQUIRE(!fs::exists(file));
    host.abi = SUNWARD_SCRIPT_ABI;
    REQUIRE(initialize(&host) == SUNWARD_OK);
    REQUIRE(fs::exists(file));
    const auto defaults = read(file);
    REQUIRE(defaults.find("Enabled=1\r\n") != std::string::npos);
    REQUIRE(defaults.find("FrameRateDiv=0\r\n") != std::string::npos);
    REQUIRE(initialize(&host) == SUNWARD_OK); // Never overwrite user settings.
    REQUIRE(read(file) == defaults);
    REQUIRE(messages.load() > 0);
    shutdown();

    const std::string valid = "[Intro]\r\nEnabled=1\r\n"
        "Width=1920\r\nHeight=1080\r\nFrames=120\r\n"
        "FrameRate=30\r\nFrameRateDiv=1\r\n";
    write(file, valid);
    REQUIRE(configure(fixture.root.c_str()) == 1);
    REQUIRE(skip(1920, 1080, 120, 30, 1, 1) == 0); // Looping is never skipped.
    REQUIRE(skip(1280, 1080, 120, 30, 1, 0) == 0);
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 1);
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 0);
    REQUIRE(configure(fixture.root.c_str()) == 1); // Reload re-arms.
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 1);

    REQUIRE(configure(fixture.root.c_str()) == 1);
    std::atomic<int> wins{0};
    std::vector<std::thread> callers;
    for (unsigned i = 0; i != 24; ++i)
        callers.emplace_back([&] { wins += static_cast<int>(skip(1920, 1080, 120, 30, 1, 0)); });
    for (auto& worker : callers) worker.join();
    REQUIRE(wins.load() == 1); // Exactly one frame, even under contention.

    write(file, "; customized, preserve bytes\r\n[Intro]\r\nEnabled=0\r\n");
    REQUIRE(configure(fixture.root.c_str()) == 0);
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 0);
    const auto customized = read(file);
    REQUIRE(initialize(&host) == SUNWARD_OK);
    REQUIRE(read(file) == customized);
    shutdown();

    write(file, "[Intro]\r\nEnabled=1\r\nWidth=4294967296\r\n"
        "Height=1080\r\nFrames=120\r\nFrameRate=30\r\nFrameRateDiv=1\r\n");
    REQUIRE(configure(fixture.root.c_str()) == 1);
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 0); // Overflow disarms policy.
    write(file, "[Intro]\r\nEnabled=1\r\nWidth=-1\r\n"
        "Height=1080\r\nFrames=120\r\nFrameRate=30\r\nFrameRateDiv=1\r\n");
    REQUIRE(configure(fixture.root.c_str()) == 1);
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 0);
    write(file, valid);
    REQUIRE(configure(fixture.root.c_str()) == 1);
    REQUIRE(configure(L"relative") == 0);
    REQUIRE(skip(1920, 1080, 120, 30, 1, 0) == 0); // Invalid reload clears stale match.
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        REQUIRE(argc == 2);
        cases(argv[1]);
        std::cout << "NoIntro SDK config, early ABI, one-shot and concurrent policy PASS ("
            << checks << " assertions)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
