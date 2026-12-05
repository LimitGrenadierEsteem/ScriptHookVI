#pragma once
#include <filesystem>
#include <array>
#include <cstdint>
#include <string>
#include <vector>
namespace sunward {
struct ScriptSpec {
    std::filesystem::path path;
    std::string id, version;
    bool enabled = true;
    std::vector<std::string> dependencies;
    std::vector<std::array<std::uint16_t,4>> game_file_versions;
    std::vector<std::string> game_builds;
};
// ASI files without sidecars remain independent legacy modules.
// Schema 1 dependencies are ID-only. Schema 2 uses {id, major, min_minor};
// Schema 3 constrains selected executable PE FileVersion (wrapper metadata).
// Schema 4 constrains the exact guest image BLAKE3 build identity.
// constrained providers require strict numeric major.minor.patch, with equal
// major and minor >= min_minor. Patch is descriptive. All metadata and version
// constraints are validated before returning a plan or loading native code.
std::vector<ScriptSpec> plan_scripts(const std::filesystem::path& directory,
    const std::vector<std::filesystem::path>& discovered);
}
