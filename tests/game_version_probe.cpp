#include <sunward_script_hook.h>
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
unsigned checks = 0;
#define REQUIRE(x) do { ++checks; if (!(x)) \
    throw std::runtime_error("Game-version logging: " #x); } while (false)

struct Fixture final {
    fs::path root;
    explicit Fixture() {
        root = fs::temp_directory_path() / (L"sunward-game-version-"
            + std::to_wstring(GetCurrentProcessId()) + L"-"
            + std::to_wstring(GetTickCount64()));
        REQUIRE(fs::create_directory(root));
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};
std::string log_text(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    REQUIRE(bool(input));
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
void assert_contains(const std::string& data, const char* text) {
    REQUIRE(data.find(text) != std::string::npos);
}
void tests(const fs::path& fixture_executable, const fs::path& fixture_plugin) {
    Fixture fixture;
    const auto game = fixture.root / L"GTA6.exe";
    REQUIRE(fs::copy_file(fixture_executable, game));
    REQUIRE(SunwardHookAbi() == SUNWARD_SCRIPT_ABI);
    REQUIRE(SunwardHookVersion() == SUNWARD_HOOK_VERSION);
    REQUIRE(SunwardHookConfigureGameExecutable(L"relative.exe") == SUNWARD_INVALID_ARGUMENT);
    REQUIRE(SunwardHookConfigureGameExecutable((fixture.root / L"missing.exe").c_str())
        == SUNWARD_INVALID_ARGUMENT);
    REQUIRE(SunwardHookConfigureGameExecutable(fixture.root.c_str()) == SUNWARD_INVALID_ARGUMENT);
    REQUIRE(SunwardHookConfigureGameExecutable(game.c_str()) == SUNWARD_OK);
    SunwardGameIntegrationV1 integration{};
    integration.size=sizeof(integration);
    integration.version=SUNWARD_GAME_INTEGRATION_VERSION;
    integration.flags=SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE|SUNWARD_GAME_INTEGRATION_CODEVIEW_PRESENT;
    integration.machine=SUNWARD_GAME_MACHINE_X64;
    integration.features=SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK
        |SUNWARD_GAME_FEATURE_INPUT_SNAPSHOT|SUNWARD_GAME_FEATURE_PC_MEMORY
        |SUNWARD_GAME_FEATURE_PC_GRAPHICS|SUNWARD_GAME_FEATURE_PC_BVH;
    integration.image_base=0x140000000ull;
    integration.image_size=0x0b06d000u;
    integration.entry_rva=0x056a1ec8u;
    integration.import_modules=68;integration.imports_total=587;
    integration.imports_hle=93;integration.imports_host=456;integration.imports_title=38;
    integration.dependency_modules=1;integration.dependency_imports_total=151;
    integration.dependency_imports_hle=18;integration.dependency_imports_host=133;
    integration.export_count=1;integration.export_flags=SUNWARD_GAME_EXPORT_PC_ALLOCATION_HOOKS;
    integration.tls_callback_count=2;
    memset(integration.build_blake3,'a',64);
    strcpy_s(integration.codeview_key,"2A6912BAEB4F427F4C4C44205044422E1");
    static_assert(sizeof(SunwardGameIntegrationV1)==224);
    auto invalid=integration;
    invalid.size=8;
    REQUIRE(SunwardHookConfigureGameIntegration(&invalid)==SUNWARD_INVALID_ARGUMENT);
    invalid=integration;invalid.imports_missing=1;
    REQUIRE(SunwardHookConfigureGameIntegration(&invalid)==SUNWARD_INVALID_ARGUMENT);
    REQUIRE(sizeof(integration)==224);
    auto invalid_integration=integration;
    invalid_integration.build_blake3[0]='g';
    REQUIRE(SunwardHookConfigureGameIntegration(&invalid_integration)==SUNWARD_INVALID_ARGUMENT);
    invalid_integration=integration;
    ++invalid_integration.imports_total;
    REQUIRE(SunwardHookConfigureGameIntegration(&invalid_integration)==SUNWARD_INVALID_ARGUMENT);
    REQUIRE(SunwardHookConfigureGameIntegration(&integration)==SUNWARD_OK);
    REQUIRE(fs::create_directory(fixture.root/L"scripts"));
    const auto script=fixture.root/L"scripts"/L"version-dependent.asi";
    { std::ofstream out(script); out<<"intentionally invalid ASI"; }
    { std::ofstream out(fixture.root/L"scripts"/L"version-dependent.asi.json");
      out<<R"({"schema":3,"id":"version-dependent","version":"1.0.0","game_file_versions":["9.9.9.9"]})"; }
    const auto build_script=fixture.root/L"scripts"/L"z-build-dependent.asi";
    REQUIRE(fs::copy_file(fixture_plugin,build_script));
    { std::ofstream out(fixture.root/L"scripts"/L"z-build-dependent.asi.json");
      out<<R"({"schema":4,"id":"build-dependent","version":"1.0.0","game_builds":["aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"]})"; }
    REQUIRE(SunwardHookInitialize(fixture.root.c_str()) == SUNWARD_OK);
    SunwardModuleInfoV1 module{};
    REQUIRE(SunwardHookGetModuleInfo(0,&module,sizeof(module))==SUNWARD_OK);
    REQUIRE(module.state==SUNWARD_MODULE_GAME_VERSION_REJECTED && module.win32_error==0);
    SunwardModuleInfoV1 build_module{};
    REQUIRE(SunwardHookGetModuleInfo(1,&build_module,sizeof(build_module))==SUNWARD_OK);
    REQUIRE(build_module.state==SUNWARD_MODULE_ACTIVE);
    REQUIRE(SunwardHookLoadedCount()==1);
    REQUIRE(SunwardHookConfigureGameExecutable(game.c_str()) == SUNWARD_BUSY);
    REQUIRE(SunwardHookConfigureGameIntegration(&integration)==SUNWARD_BUSY);
    SunwardGameIntegrationV1 observed{};
    REQUIRE(SunwardHookGetGameIntegration(&observed,sizeof(observed))==SUNWARD_OK);
    REQUIRE(observed.imports_total==587&&observed.imports_missing==0
        &&observed.dependency_imports_total==151);
    REQUIRE(observed.features==integration.features);
    SunwardGameIdentityV1 identity{};
    REQUIRE(SunwardHookGetGameIdentity(&identity,sizeof(identity))==SUNWARD_OK);
    REQUIRE(identity.version==1 && identity.process_id==GetCurrentProcessId()
        && identity.machine==SUNWARD_GAME_MACHINE_X64);
    REQUIRE((identity.flags & (SUNWARD_GAME_VERSION_KNOWN|SUNWARD_GAME_RUNTIME_PATH))
        ==(SUNWARD_GAME_VERSION_KNOWN|SUNWARD_GAME_RUNTIME_PATH));
    REQUIRE(identity.file_version[0]==3 && identity.file_version[1]==6
        && identity.file_version[2]==1 && identity.file_version[3]==42);
    REQUIRE(SunwardHookGetGameIdentity(&identity,sizeof(identity)-1)==SUNWARD_INVALID_ARGUMENT);
    SunwardTitleVersionV1 title{};
    REQUIRE(SunwardHookGetTitleVersion(&title,sizeof(title))==SUNWARD_OK);
    REQUIRE(title.flags==(SUNWARD_TITLE_BUILD_KNOWN|SUNWARD_TITLE_RUNNING_OBSERVED));
    REQUIRE(title.source==SUNWARD_TITLE_VERSION_UNKNOWN);
    REQUIRE(title.package_version[0]==0 && title.package_version[3]==0);
    REQUIRE(SunwardHookGetTitleVersion(&title,sizeof(title)-1)==SUNWARD_INVALID_ARGUMENT);
    REQUIRE(SunwardHookShutdown() == SUNWARD_OK);
    REQUIRE(SunwardHookGetTitleVersion(&title,sizeof(title))==SUNWARD_NOT_READY);
    REQUIRE(SunwardHookGetGameIdentity(&identity,sizeof(identity))==SUNWARD_NOT_READY);
    REQUIRE(SunwardHookGetGameIntegration(&observed,sizeof(observed))==SUNWARD_NOT_READY);
    auto log = log_text(fixture.root / L"ScriptHookVI.log");
    assert_contains(log, "in-process game attachment: GTA6.exe");
    assert_contains(log, "ExecutableFileVersion: 3.6.1.42");
    assert_contains(log, "ProductVersion: 3.6.1.42");
    assert_contains(log, "selected executable PE VERSIONINFO");
    assert_contains(log, "Hook: 0.4.15");
    assert_contains(log, "Guest build BLAKE3: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    assert_contains(log, "Imports=587/587 (HLE=93, Host=456, Title=38, Missing=0)");
    assert_contains(log, "Game/runtime API binding and adapter evidence:");
    assert_contains(log, "pcvm memory API");
    assert_contains(log, "Gameplay API status: Entity, Player and World interfaces are not exposed");
    assert_contains(log, "ABI: 1");
    assert_contains(log, "Architecture: x64");
    assert_contains(log, "PID: ");
    assert_contains(log, "initialization OK");
    assert_contains(log, "Script Hook VI 0.4.15 loaded");
    assert_contains(log, "Executable version compatibility: REJECTED");
    assert_contains(log, "Guest build compatibility: MATCH");
    assert_contains(log, "Script Hook VI SDK lifecycle example initialized");
    assert_contains(log, "Guest DLL dependencies: 1 modules");
    assert_contains(log, "Game version: UNKNOWN");
    // A verified guest version is independent of the outer fixture's 3.6.1.42.
    strcpy_s(integration.build_blake3,"95c24bede05a86a50481df15412d59dc117a6b949bc190ceff1084e4fb3a22f9");
    REQUIRE(SunwardHookConfigureGameIntegration(&integration)==SUNWARD_OK);
    REQUIRE(SunwardHookInitialize(fixture.root.c_str())==SUNWARD_OK);
    REQUIRE(SunwardHookGetTitleVersion(&title,sizeof(title))==SUNWARD_OK);
    REQUIRE(title.flags==(SUNWARD_TITLE_BUILD_KNOWN|SUNWARD_TITLE_RUNNING_OBSERVED|SUNWARD_TITLE_PACKAGE_VERSION_KNOWN));
    REQUIRE(title.source==SUNWARD_TITLE_VERSION_PACKAGE_CATALOG);
    REQUIRE(title.package_version[0]==1 && title.package_version[1]==0
        && title.package_version[2]==2 && title.package_version[3]==1);
    REQUIRE(SunwardHookGetGameIdentity(&identity,sizeof(identity))==SUNWARD_OK);
    REQUIRE(identity.file_version[0]==3 && identity.file_version[3]==42);
    REQUIRE(SunwardHookShutdown()==SUNWARD_OK);
    log=log_text(fixture.root/L"ScriptHookVI.log");
    assert_contains(log,"Game version: 1.0.2.1 | Source: package manifests, exact running guest build match");
    // Binding only does not prove that the matched guest is running.
    integration.features &= ~SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK;
    REQUIRE(SunwardHookConfigureGameIntegration(&integration)==SUNWARD_OK);
    REQUIRE(SunwardHookInitialize(fixture.root.c_str())==SUNWARD_OK);
    REQUIRE(SunwardHookGetTitleVersion(&title,sizeof(title))==SUNWARD_OK);
    REQUIRE(title.flags==SUNWARD_TITLE_BUILD_KNOWN);
    REQUIRE(title.source==SUNWARD_TITLE_VERSION_UNKNOWN);
    REQUIRE(SunwardHookShutdown()==SUNWARD_OK);

    // Same root with an unversioned EXE: do not make up a game version.
    {
        std::ofstream output(game, std::ios::binary | std::ios::trunc);
        output << "not a versioned PE";
        output.close();
        REQUIRE(bool(output));
    }
    REQUIRE(SunwardHookConfigureGameExecutable(nullptr) == SUNWARD_OK);
    REQUIRE(SunwardHookConfigureGameIntegration(nullptr) == SUNWARD_OK);
    REQUIRE(SunwardHookInitialize(fixture.root.c_str()) == SUNWARD_OK);
    REQUIRE(SunwardHookGetGameIdentity(&identity,sizeof(identity))==SUNWARD_OK);
    REQUIRE(!(identity.flags & SUNWARD_GAME_VERSION_KNOWN));
    REQUIRE(SunwardHookGetTitleVersion(&title,sizeof(title))==SUNWARD_OK);
    REQUIRE(title.flags==0 && title.source==SUNWARD_TITLE_VERSION_UNKNOWN);
    REQUIRE(SunwardHookGetModuleInfo(0,&module,sizeof(module))==SUNWARD_OK);
    REQUIRE(module.state==SUNWARD_MODULE_GAME_VERSION_REJECTED && module.win32_error==0);
    REQUIRE(SunwardHookGetModuleInfo(1,&build_module,sizeof(build_module))==SUNWARD_OK);
    REQUIRE(build_module.state==SUNWARD_MODULE_GAME_VERSION_REJECTED);
    REQUIRE(SunwardHookShutdown() == SUNWARD_OK);
    log = log_text(fixture.root / L"ScriptHookVI.log");
    assert_contains(log, "in-process game attachment: GTA6.exe");
    assert_contains(log, "ExecutableFileVersion: UNKNOWN");
    assert_contains(log, "PE VERSIONINFO unavailable");
    assert_contains(log, "executable PE FileVersion UNKNOWN");
    assert_contains(log, "guest build identity UNKNOWN");

    // The full path registration must belong to this initialization's game root.
    const auto sub = fixture.root / L"other";
    REQUIRE(fs::create_directory(sub));
    const auto other = sub / L"OtherGame.exe";
    REQUIRE(fs::copy_file(fixture_executable, other));
    REQUIRE(SunwardHookConfigureGameExecutable(other.c_str()) == SUNWARD_OK);
    REQUIRE(SunwardHookInitialize(fixture.root.c_str()) == SUNWARD_INVALID_ARGUMENT);
    REQUIRE(SunwardHookConfigureGameExecutable(nullptr) == SUNWARD_OK);

    REQUIRE(fs::remove(game));
    REQUIRE(SunwardHookInitialize(fixture.root.c_str()) == SUNWARD_OK);
    REQUIRE(SunwardHookShutdown() == SUNWARD_OK);
    log = log_text(fixture.root / L"ScriptHookVI.log");
    assert_contains(log, "ExecutableFileVersion: UNKNOWN");
    assert_contains(log, "game executable not found");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        REQUIRE(argc == 3);
        tests(argv[1],argv[2]);
        std::cout << "In-process game EXE version and log verification PASS ("
            << checks << " assertions)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
