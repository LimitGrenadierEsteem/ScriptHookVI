#include "sunward_script_hook.h"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <thread>
#include <string>
#include <fstream>
namespace fs = std::filesystem;
#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL: " #x "\n"; return 1; } } while (0)
static unsigned starts = 0, stops = 0;
static int32_t __cdecl monitor_control(uint32_t enabled) {
    if (enabled == 1) ++starts; else if (enabled == 0) ++stops; else return SUNWARD_INVALID_ARGUMENT;
    return SUNWARD_OK;
}
int wmain(int argc, wchar_t** argv) {
    CHECK(argc == 3);
    auto root = fs::temp_directory_path() / (L"sunward-hook-test-" + std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));
    struct Cleanup { fs::path path; ~Cleanup(){ std::error_code ec; fs::remove_all(path, ec); } } cleanup{root};
    CHECK(SunwardHookAbi() == 1);
    CHECK(SunwardHookVersion() == SUNWARD_HOOK_VERSION);
    CHECK(SunwardHookTick(0) == SUNWARD_NOT_READY);
    SunwardGameIntegrationV1 report{}, snapshot{};
    report.size = sizeof(report);
    report.version = SUNWARD_GAME_INTEGRATION_VERSION;
    report.flags = SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE;
    report.machine = SUNWARD_GAME_MACHINE_X64;
    report.image_base = 0x140000000ull;
    report.image_size = 0x10000;
    report.entry_rva = 0x1000;
    for (size_t i = 0; i < 64; ++i) report.build_blake3[i] = 'A';
    CHECK(SunwardHookConfigureGameIntegration(&report) == SUNWARD_OK);
    CHECK(SunwardHookGetGameIntegration(&snapshot, sizeof(snapshot)) == SUNWARD_OK);
    CHECK(snapshot.build_blake3[0] == 'a' && snapshot.build_blake3[63] == 'a');
    auto bad_report = report;
    bad_report.entry_rva = report.image_size;
    CHECK(SunwardHookConfigureGameIntegration(&bad_report) == SUNWARD_INVALID_ARGUMENT);
    bad_report = report;
    bad_report.image_base = UINT64_MAX - 1;
    CHECK(SunwardHookConfigureGameIntegration(&bad_report) == SUNWARD_INVALID_ARGUMENT);
    bad_report = report;
    bad_report.imports_total = 1;
    CHECK(SunwardHookConfigureGameIntegration(&bad_report) == SUNWARD_INVALID_ARGUMENT);
    CHECK(SunwardHookGetGameIntegration(&snapshot, sizeof(snapshot)) == SUNWARD_OK);
    CHECK(snapshot.image_base == report.image_base && snapshot.entry_rva == report.entry_rva);
    CHECK(SunwardHookConfigureGameIntegration(nullptr) == SUNWARD_OK);
    CHECK(SunwardHookGetGameIntegration(&snapshot, sizeof(snapshot)) == SUNWARD_NOT_READY);
    CHECK(SunwardHookInitialize(L"relative") == SUNWARD_INVALID_ARGUMENT);
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(fs::is_directory(root / L"scripts"));
    CHECK(SunwardHookLoadedCount() == 0);
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_BUSY);
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    fs::copy_file(argv[1], root / L"scripts" / L"example.asi");
    fs::copy_file(argv[1], root / L"scripts" / L"ignored.dll");
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 1);
    CHECK(SunwardHookTick(0.016) == SUNWARD_OK);
    CHECK(SunwardHookTick(-1) == SUNWARD_INVALID_ARGUMENT);
    int status = 0;
    std::thread other([&] { status = SunwardHookTick(0); });
    other.join();
    CHECK(status == SUNWARD_WRONG_THREAD);
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 0);
    CHECK(SunwardHookShutdown() == SUNWARD_NOT_READY);
    CHECK(starts == 0 && stops == 0);
    fs::copy_file(argv[2], root / L"scripts" / L"SunwardPerformanceMonitor.asi");
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 1); // No monitor service available.
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    CHECK(SunwardHookConfigureMonitor(monitor_control) == SUNWARD_OK);
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 2);
    CHECK(starts == 1 && stops == 0);
    CHECK(SunwardHookConfigureMonitor(nullptr) == SUNWARD_BUSY);
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    CHECK(starts == 1 && stops == 1);
    fs::remove(root / L"scripts" / L"SunwardPerformanceMonitor.asi");
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 1);
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    CHECK(starts == 1 && stops == 1);
    // Directory discovery works without a central manifest, even if an
    // unrelated manifest.json is present. Sidecars are optional.
    { std::ofstream f(root / L"scripts" / L"manifest.json"); f << "ignored"; }
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 1);
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    fs::copy_file(argv[2], root / L"scripts" / L"SunwardPerformanceMonitor.asi");
    auto sidecar = [&](const wchar_t* name, const char* json) {
        std::ofstream f(root / L"scripts" / name); f << json;
    };
    sidecar(L"example.asi.json", R"({"schema":1,"id":"example","version":"0.1.0","depends":["monitor"]})");
    sidecar(L"SunwardPerformanceMonitor.asi.json", R"({"schema":1,"id":"monitor","version":"0.1.1","enabled":false})");
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 0);
    SunwardModuleInfoV1 r{};
    CHECK(SunwardHookGetModuleInfo(0,&r,sizeof(r)) == SUNWARD_OK && r.state == SUNWARD_MODULE_DISABLED);
    CHECK(SunwardHookGetModuleInfo(1,&r,sizeof(r)) == SUNWARD_OK && r.state == SUNWARD_MODULE_DEPENDENCY_FAILED);
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    sidecar(L"SunwardPerformanceMonitor.asi.json", R"({"schema":1,"id":"monitor","version":"0.1.1","depends":["example"]})");
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_INTERNAL_ERROR);
    CHECK(SunwardHookLoadedCount() == 0);
    sidecar(L"SunwardPerformanceMonitor.asi.json", R"({"schema":1,"id":"example","version":"0.1.1"})");
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_INTERNAL_ERROR);
    sidecar(L"SunwardPerformanceMonitor.asi.json", R"({"schema":1,"id":"monitor","version":"0.1.1"})");
    CHECK(SunwardHookInitialize(root.c_str()) == SUNWARD_OK);
    CHECK(SunwardHookLoadedCount() == 2);
    CHECK(SunwardHookGetModuleInfo(0,&r,sizeof(r)) == SUNWARD_OK && std::wstring(r.name)==L"SunwardPerformanceMonitor.asi");
    CHECK(SunwardHookShutdown() == SUNWARD_OK);
    CHECK(fs::file_size(root/L"ScriptHookVI.log")>0);
    std::cout << "Script Hook lifecycle, auto discovery, sidecars and logger PASS\n";
    return 0;
}
