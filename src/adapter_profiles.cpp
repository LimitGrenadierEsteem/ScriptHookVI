#include "adapter_profiles.h"
#include <cstring>
namespace sunward::host::adapter_profiles {
namespace {
// This build has an independently computed file identity only.
// No layout, lifetime, player, or native execution contract is approved.
constexpr Profile profiles[] = {
    {"b99f876b74d4a77f03af5f878223b27bd647b5c35a79d5decd9f716504239e93",
     "",0,0,0,State::ResearchOnly}
};
}
const Profile* find(const char* build) noexcept {
    if(!build)return nullptr;
    for(const auto& profile:profiles)
        if(std::strcmp(build,profile.build)==0)return &profile;
    return nullptr;
}
bool permits(const SunwardNativeAdapterV1& declaration) noexcept {
    const auto* profile=find(declaration.build_blake3);
    return profile && profile->state==State::Approved &&
        profile->revision==declaration.revision &&
        std::strcmp(profile->evidence_digest,declaration.evidence_sha256)==0 &&
        (profile->evidence&declaration.evidence)==declaration.evidence &&
        (profile->commands&declaration.supported_commands)==declaration.supported_commands;
}
}
