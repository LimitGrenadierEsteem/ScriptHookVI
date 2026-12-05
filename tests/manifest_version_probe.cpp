#include "manifest.h"
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
static void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
struct Fixture {
    fs::path root;
    std::vector<fs::path> paths;
    Fixture() {
        root = fs::temp_directory_path() /
            (L"sunward-manifest-version-" + std::to_wstring(GetCurrentProcessId())
                + L"-" + std::to_wstring(GetTickCount64()));
        check(fs::create_directory(root), "create temporary directory");
        paths = {root / L"a_consumer.asi", root / L"z_provider.asi", root / L"legacy.asi"};
        for (const auto& path : paths) write(path, "parser-only fixture");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    static void write(const fs::path& path, const std::string& value) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << value;
        out.close();
        check(bool(out), "write fixture");
    }
    void metadata(const std::string& provider, const std::string& consumer) const {
        auto provider_path = paths[1]; provider_path += L".json";
        auto consumer_path = paths[0]; consumer_path += L".json";
        write(provider_path, provider);
        write(consumer_path, consumer);
    }
    std::vector<sunward::ScriptSpec> plan() const {
        return sunward::plan_scripts(root, paths);
    }
    void rejects(const std::string& provider, const std::string& consumer,
        const char* reason = nullptr) const {
        metadata(provider, consumer);
        try {
            (void)plan();
        } catch (const std::exception& error) {
            if (reason && std::string(error.what()).find(reason) == std::string::npos)
                throw std::runtime_error(std::string("unexpected rejection: ") + error.what());
            return;
        }
        throw std::runtime_error("invalid metadata unexpectedly accepted");
    }
};
static std::string module(uint32_t schema, const std::string& id,
    const std::string& version, const std::string& dependencies = {}) {
    return "{\"schema\":" + std::to_string(schema) + ",\"id\":\"" + id
        + "\",\"version\":\"" + version + "\""
        + (dependencies.empty() ? "" : ",\"depends\":" + dependencies) + "}";
}
int main() {
    try {
        Fixture f;
        const auto provider = [](const std::string& version, uint32_t schema = 2) {
            return module(schema, "provider", version);
        };
        const auto consumer = [](const std::string& dependency =
            R"([{"id":"provider","major":1,"min_minor":3}])") {
            return module(2, "consumer", "1.0.0", dependency);
        };
        const auto ordered = [&](const std::string& p, const std::string& c) {
            f.metadata(p, c);
            const auto plan = f.plan();
            check(plan.size() == 3, "all discovered ASIs retained");
            check(plan[0].id == "provider" && plan[1].id == "consumer",
                "dependency precedes consumer");
            check(plan[1].dependencies == std::vector<std::string>{"provider"},
                "host ID dependency contract preserved");
            check(plan[2].id.empty() && plan[2].path == f.paths[2],
                "ASI without a sidecar retained");
        };

        // Schema 1 stays ID-only, including nonnumeric legacy version labels.
        ordered(provider("release.a", 1),
            module(1, "consumer", "beta-2", R"(["provider"])"));
        // A consumer may constrain a legacy provider that declares a numeric version.
        ordered(provider("1.3.0", 1), consumer());
        ordered(provider("1.3.0"), consumer());
        ordered(provider("1.4.0"), consumer());
        ordered(provider("1.3.4294967295"), consumer()); // Patch does not affect matching.
        ordered(provider("0.0.0"),
            consumer(R"([{"id":"provider","major":0,"min_minor":0}])"));
        ordered(provider("4294967295.4294967295.4294967295"),
            consumer(R"([{"id":"provider","major":4294967295,"min_minor":4294967295}])"));

        f.rejects(provider("2.3.0"), consumer(), "dependency version incompatible");
        f.rejects(provider("0.9.9"), consumer(), "dependency version incompatible");
        f.rejects(provider("1.2.99"), consumer(), "dependency version incompatible");
        f.rejects(provider("release.a", 1), consumer(), "numeric provider version");
        f.rejects(provider("1.3.0"),
            consumer(R"([{"id":"missing","major":1,"min_minor":0}])"), "unknown ASI dependency");

        // Numeric versions are exactly three decimal uint32 components.
        for (const std::string invalid : {"1", "1.2", "1.2.3.4", "01.3.0", "1.03.0",
            "1.3.00", "1.3.-1", "1.3.x", "1..0", ".3.0", "1.3.",
            "1.3.0-beta", "1.3.0+build", "4294967296.3.0", "1.4294967296.0",
            "1.3.4294967296"}) {
            f.rejects(provider(invalid), consumer());
        }
        // Constraints must be JSON integers, not numeric strings or coerced values.
        for (const std::string invalid : {"-1", "4294967296", "1.0", "\"1\"", "true", "null"}) {
            f.rejects(provider("1.3.0"),
                consumer("[{\"id\":\"provider\",\"major\":" + invalid + ",\"min_minor\":0}]"),
                "invalid dependency major");
            f.rejects(provider("1.3.0"),
                consumer("[{\"id\":\"provider\",\"major\":1,\"min_minor\":" + invalid + "}]"),
                "invalid dependency min_minor");
        }
        f.rejects(provider("1.3.0"), consumer(R"(["provider"])"),
            "schema 2 dependency must be an object");
        f.rejects(provider("1.3.0"), consumer(R"({"id":"provider","major":1,"min_minor":0})"),
            "invalid dependencies array");
        f.rejects(provider("1.3.0"),
            consumer(R"([{"id":"provider","major":1}])"));
        f.rejects(provider("1.3.0"),
            consumer(R"([{"id":"provider","major":1,"min_minor":0,"optional":true}])"),
            "unknown dependency field");
        f.rejects(provider("1.3.0"),
            consumer(R"([{"id":"provider","major":1,"min_minor":0},{"id":"provider","major":1,"min_minor":1}])"),
            "invalid or duplicate dependency");
        f.rejects(provider("1.3.0"),
            consumer(R"([{"id":"provider","major":1,"major":2,"min_minor":0}])"),
            "duplicate sidecar key");
        f.rejects(provider("1.3.0"),
            consumer(R"([{"id":"Provider","major":1,"min_minor":0}])"),
            "invalid or duplicate dependency");
        f.rejects(provider("1.3.0"),
            module(1, "consumer", "1.0.0", R"([{"id":"provider","major":1,"min_minor":0}])"));
        f.rejects(provider("1.3.0"), module(3, "consumer", "1.0.0"), "invalid sidecar schema");
        f.rejects(provider("1.3.0"),
            R"({"schema":2.0,"id":"consumer","version":"1.0.0"})", "invalid sidecar schema");
        f.rejects(provider("1.3.0"), module(2, "provider", "1.0.0"), "duplicate module id");
        f.rejects(module(2, "provider", "1.3.0",
            R"([{"id":"consumer","major":1,"min_minor":0}])"), consumer(), "cyclic ASI dependency");

        f.metadata(provider("1.3.0"), R"({"schema":3,"id":"consumer","version":"1.0.0","game_file_versions":["3.6.1.42","9.9.25.0"]})");
        const auto constrained=f.plan();
        check(constrained[0].game_file_versions.size()==2
            && constrained[0].game_file_versions[0][3]==42,"game version allowlist");
        f.rejects(provider("1.3.0"),R"({"schema":3,"id":"consumer","version":"1.0.0","game_file_versions":[]})");
        f.rejects(provider("1.3.0"),R"({"schema":3,"id":"consumer","version":"1.0.0","game_file_versions":["3.6.1.65536"]})");
        f.rejects(provider("1.3.0"),R"({"schema":3,"id":"consumer","version":"1.0.0","game_file_versions":["3.6.01.42"]})");
        f.rejects(provider("1.3.0"),R"({"schema":3,"id":"consumer","version":"1.0.0","game_file_versions":["3.6.1.42","3.6.1.42"]})");
        f.metadata(provider("1.3.0"), R"({"schema":4,"id":"consumer","version":"1.0.0","game_builds":["95c24bede05a86a50481df15412d59dc117a6b949bc190ceff1084e4fb3a22f9"]})");
        const auto exact_build=f.plan();
        const auto match=std::find_if(exact_build.begin(),exact_build.end(),
            [](const auto& spec){return spec.id=="consumer";});
        check(match!=exact_build.end()&&match->game_builds.size()==1
            &&match->game_builds[0]=="95c24bede05a86a50481df15412d59dc117a6b949bc190ceff1084e4fb3a22f9",
            "schema 4 exact guest build identity");
        f.rejects(provider("1.3.0"),R"({"schema":4,"id":"consumer","version":"1.0.0","game_builds":["not-a-hash"]})");
        f.rejects(provider("1.3.0"),R"({"schema":4,"id":"consumer","version":"1.0.0","game_builds":[]})");
        f.rejects(provider("1.3.0"),R"({"schema":4,"id":"consumer","version":"1.0.0","game_builds":["95c24bede05a86a50481df15412d59dc117a6b949bc190ceff1084e4fb3a22f9"],"game_file_versions":["9.9.27.0"]})");
        // Disabled modules remain in the validated plan; the host enforces readiness.
        f.metadata(R"({"schema":2,"id":"provider","version":"1.3.0","enabled":false})", consumer());
        const auto disabled = f.plan();
        check(disabled.size() == 3 && !disabled[0].enabled
            && disabled[1].dependencies[0] == "provider", "disabled dependency retained");
        // No central manifest or sidecar is required for ordinary discovered ASIs.
        for (const auto& path : f.paths) {
            auto sidecar = path; sidecar += L".json";
            fs::remove(sidecar);
        }
        Fixture::write(f.root / L"manifest.json", "ignored central file");
        const auto plain = f.plan();
        check(plain.size() == 3 && plain[0].path == f.paths[0]
            && plain[0].id.empty(), "directory-first legacy discovery preserved");
        std::cout << "Manifest schemas 1/2, numeric constraints, ordering and invalid-input checks PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
