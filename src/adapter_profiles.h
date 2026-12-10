#pragma once
#include "sunward_native_adapter.h"
namespace sunward::host::adapter_profiles {
enum class State : uint32_t { Unknown=0, ResearchOnly=1, Approved=2 };
struct Profile {
    const char* build;
    const char* evidence_digest;
    uint32_t revision, evidence, commands;
    State state;
};
const Profile* find(const char* build) noexcept;
bool permits(const SunwardNativeAdapterV1& declaration) noexcept;
}
