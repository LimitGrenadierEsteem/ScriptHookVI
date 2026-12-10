#include "gameplay_bridge.h"
#include "sunward_gameplay_runtime.h"
#include "host_internal.h"
#include "game_session.h"
#include "native_adapter.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace sunward::host::gameplay {
namespace {
struct Entry { uint64_t lifetime; SunwardEntitySnapshotV1 value; };
std::vector<Entry> entries;
SunwardGameplayLifecycleStatsV1 lifecycle{};
uint64_t generation = 0, generation_counter = 0, id_counter = 0;
uint64_t world_generation = 0, published_frame = 0, player_lifetime = 0;
auto find_lifetime(const std::vector<Entry>& source, uint64_t id) {
    return std::lower_bound(source.begin(), source.end(), id,
        [](const Entry& entry, uint64_t key) { return entry.lifetime < key; });
}
}
void reset() noexcept {
    entries.clear();
    lifecycle={};
    generation = world_generation = published_frame = player_lifetime = 0;
}
bool available() noexcept {
    const auto& frame = current_frame_context();
    return generation != 0 && frame.size != 0 && frame.frame == published_frame;
}
bool snapshot_matches(uint64_t frame,uint64_t world) noexcept {
    return generation && frame && world && published_frame==frame && world_generation==world;
}
bool resolve_runtime(uint64_t frame,uint64_t world,SunwardEntityHandleV1 handle,uint64_t& lifetime) noexcept {
    lifetime=0;
    if(!snapshot_matches(frame,world) || !handle.id || handle.generation!=generation)return false;
    const auto found=std::find_if(entries.begin(),entries.end(),
        [&](const Entry& entry){return entry.value.handle.id==handle.id;});
    if(found==entries.end())return false;
    lifetime=found->lifetime;
    return true;
}
int32_t read_entity(SunwardEntityHandleV1 handle, SunwardEntitySnapshotV1& out) noexcept {
    out = {};
    if (!available() || !handle.id || handle.generation != generation) return SUNWARD_NOT_READY;
    const auto found = std::find_if(entries.begin(), entries.end(),
        [&](const Entry& entry) { return entry.value.handle.id == handle.id; });
    if (found == entries.end()) return SUNWARD_NOT_READY;
    out = found->value;
    return SUNWARD_OK;
}
int32_t read_player(SunwardEntitySnapshotV1& out) noexcept {
    out = {};
    if (!available() || !player_lifetime) return SUNWARD_NOT_READY;
    const auto found = find_lifetime(entries, player_lifetime);
    if (found == entries.end() || found->lifetime != player_lifetime) return SUNWARD_NOT_READY;
    out = found->value;
    return SUNWARD_OK;
}
int32_t read_world(SunwardWorldSnapshotV1& out) noexcept {
    out = {};
    if (!available()) return SUNWARD_NOT_READY;
    out = {sizeof(out), 1, static_cast<uint32_t>(entries.size()), 0, generation, published_frame};
    return SUNWARD_OK;
}
int32_t entity_at(uint32_t index, SunwardEntitySnapshotV1& out) noexcept {
    out = {};
    if (!available()) return SUNWARD_NOT_READY;
    if (index >= entries.size()) return SUNWARD_INVALID_ARGUMENT;
    out = entries[index].value;
    return SUNWARD_OK;
}
namespace {
int32_t access(void* context) noexcept {
    if (owner.load(std::memory_order_acquire) != GetCurrentThreadId()) return SUNWARD_WRONG_THREAD;
    const auto* module = current_module;
    if (!module || module->host_api.module_context != context ||
        !busy.load(std::memory_order_acquire) || !module->active.load(std::memory_order_acquire) ||
        module->phase == ModulePhase::Stopping || !available()) return SUNWARD_NOT_READY;
    return SUNWARD_OK;
}
template<class T, class Fn>
int32_t read_checked(void* context, T* out, uint32_t size, Fn fn) noexcept {
    if (!out || size < sizeof(T)) return SUNWARD_INVALID_ARGUMENT;
    *out = {};
    const auto status = access(context);
    return status == SUNWARD_OK ? fn(*out) : status;
}
int32_t __cdecl entity_read(void* context, SunwardEntityHandleV1 handle, SunwardEntitySnapshotV1* out, uint32_t size) {
    return read_checked(context, out, size, [&](auto& value) { return read_entity(handle, value); });
}
int32_t __cdecl player_read(void* context, SunwardEntitySnapshotV1* out, uint32_t size) {
    return read_checked(context, out, size, read_player);
}
int32_t __cdecl world_read(void* context, SunwardWorldSnapshotV1* out, uint32_t size) {
    return read_checked(context, out, size, read_world);
}
int32_t __cdecl world_entity(void* context, uint32_t index, SunwardEntitySnapshotV1* out, uint32_t size) {
    return read_checked(context, out, size, [&](auto& value) { return entity_at(index, value); });
}
template<class T>
int32_t copy_table(const T& table, void* out, uint32_t size) noexcept {
    if (!out || size < sizeof(T)) return SUNWARD_INVALID_ARGUMENT;
    std::memcpy(out, &table, sizeof(T));
    return SUNWARD_OK;
}
}
int32_t query(void* context, const wchar_t* name, uint32_t major, uint32_t minor, void* out, uint32_t size) noexcept {
    const auto status = access(context);
    if (status != SUNWARD_OK) return status;
    if (major != 1 || minor != 0) return SUNWARD_UNSUPPORTED;
    if (wcscmp(name, SUNWARD_ENTITY_API_NAME) == 0) {
        const SunwardEntityApiV1 table{{sizeof(table),1,0,0},entity_read};
        return copy_table(table,out,size);
    }
    if (wcscmp(name, SUNWARD_PLAYER_API_NAME) == 0) {
        const SunwardPlayerApiV1 table{{sizeof(table),1,0,0},player_read};
        return copy_table(table,out,size);
    }
    if (wcscmp(name, SUNWARD_WORLD_API_NAME) == 0) {
        const SunwardWorldApiV1 table{{sizeof(table),1,0,0},world_read,world_entity};
        return copy_table(table,out,size);
    }
    return SUNWARD_UNSUPPORTED;
}

int32_t publish(const SunwardGameplayPublicationV1* info, const SunwardRuntimeEntityV1* input) {
    if (!info || info->size < sizeof(*info) || info->version != 1 || info->reserved
        || !info->world_generation || info->entity_count > SUNWARD_GAMEPLAY_MAX_ENTITIES
        || (info->entity_count && !input)) return SUNWARD_INVALID_ARGUMENT;
    if (!native_adapter::readable()) return SUNWARD_NOT_READY;
    const auto integration = game_session::integration();
    if (!integration.size || !(integration.flags & SUNWARD_GAME_INTEGRATION_REPORT_COMPLETE)
        || !(integration.features & SUNWARD_GAME_FEATURE_ORIGIN_FRAME_CALLBACK))
        return SUNWARD_NOT_READY;
    if (std::memcmp(info->build_blake3, integration.build_blake3, 65) != 0)
        return SUNWARD_UNSUPPORTED;
    const auto current = ticks.load(std::memory_order_relaxed);
    if (current == UINT64_MAX) return SUNWARD_INTERNAL_ERROR;
    const auto next_frame = current + 1;
    if (published_frame == next_frame) return SUNWARD_BUSY;
    if (world_generation && info->world_generation < world_generation)
        return SUNWARD_INVALID_ARGUMENT;
    const bool continuity = generation && world_generation == info->world_generation
        && published_frame == current;
    if (!continuity && generation_counter == UINT64_MAX) return SUNWARD_INTERNAL_ERROR;
    const auto next_generation = continuity ? generation : generation_counter + 1;
    auto next_id = id_counter;
    uint64_t retained=0;
    std::vector<Entry> next;
    next.reserve(info->entity_count);
    for (uint32_t i = 0; i < info->entity_count; ++i) {
        const auto& item = input[i];
        if (!item.lifetime_id || item.reserved || !std::isfinite(item.x)
            || !std::isfinite(item.y) || !std::isfinite(item.z)) return SUNWARD_INVALID_ARGUMENT;
        uint64_t id = 0;
        if (continuity) {
            const auto prior = find_lifetime(entries, item.lifetime_id);
            if (prior != entries.end() && prior->lifetime == item.lifetime_id)
                id = prior->value.handle.id;
            if(id)++retained;
        }
        if (!id) {
            if (next_id == UINT64_MAX) return SUNWARD_INTERNAL_ERROR;
            id = ++next_id;
        }
        next.push_back({item.lifetime_id, {sizeof(SunwardEntitySnapshotV1), 1,
            {next_generation, id}, item.kind, 0, item.x, item.y, item.z}});
    }
    std::sort(next.begin(), next.end(), [](const Entry& a, const Entry& b) {
        return a.lifetime < b.lifetime;
    });
    if (std::adjacent_find(next.begin(), next.end(), [](const Entry& a, const Entry& b) {
        return a.lifetime == b.lifetime;
    }) != next.end()) return SUNWARD_INVALID_ARGUMENT;
    if (info->player_lifetime_id) {
        const auto player = find_lifetime(next, info->player_lifetime_id);
        if (player == next.end() || player->lifetime != info->player_lifetime_id)
            return SUNWARD_INVALID_ARGUMENT;
    }
    // Counters describe the exposed snapshot set only; do not infer native frees.
    ++lifecycle.publications;
    lifecycle.admitted+=next.size()-retained;
    lifecycle.retained+=retained;
    lifecycle.retired+=entries.size()-retained;
    if(generation && !continuity)++lifecycle.discontinuities;
    entries.swap(next);
    generation = next_generation;
    generation_counter = next_generation;
    id_counter = next_id;
    world_generation = info->world_generation;
    published_frame = next_frame;
    player_lifetime = info->player_lifetime_id;
    lifecycle.size=sizeof(lifecycle);lifecycle.version=1;
    lifecycle.active_entities=static_cast<uint32_t>(entries.size());
    lifecycle.generation=generation;lifecycle.frame=published_frame;
    lifecycle.world_generation=world_generation;
    return SUNWARD_OK;
}
}
extern "C" int32_t __cdecl SunwardHookPublishGameplaySnapshot(
    const SunwardGameplayPublicationV1* info, const SunwardRuntimeEntityV1* entities) {
    using namespace sunward::host;
    Gate gate;
    if (!gate.acquired) return SUNWARD_BUSY;
    const auto thread = owner.load(std::memory_order_acquire);
    if (!thread) return SUNWARD_NOT_READY;
    if (thread != GetCurrentThreadId()) return SUNWARD_WRONG_THREAD;
    try { return gameplay::publish(info, entities); }
    catch (...) { return SUNWARD_INTERNAL_ERROR; }
}

extern "C" int32_t __cdecl SunwardHookGetGameplayLifecycleStats(SunwardGameplayLifecycleStatsV1* out,uint32_t size){
    using namespace sunward::host;
    if(!out || size<sizeof(*out))return SUNWARD_INVALID_ARGUMENT;
    *out={};
    Gate gate;if(!gate.acquired)return SUNWARD_BUSY;
    const auto thread=owner.load(std::memory_order_acquire);
    if(!thread)return SUNWARD_NOT_READY;
    if(thread!=GetCurrentThreadId())return SUNWARD_WRONG_THREAD;
    *out=gameplay::lifecycle;
    return out->size?SUNWARD_OK:SUNWARD_NOT_READY;
}
