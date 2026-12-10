#pragma once
#include "sunward_gameplay.h"
namespace sunward::host::gameplay {
void reset() noexcept;
bool available() noexcept;
bool snapshot_matches(uint64_t frame,uint64_t world) noexcept;
bool resolve_runtime(uint64_t frame,uint64_t world,SunwardEntityHandleV1,uint64_t& lifetime) noexcept;
int32_t query(void*, const wchar_t*, uint32_t, uint32_t, void*, uint32_t) noexcept;
int32_t read_entity(SunwardEntityHandleV1, SunwardEntitySnapshotV1&) noexcept;
int32_t read_player(SunwardEntitySnapshotV1&) noexcept;
int32_t read_world(SunwardWorldSnapshotV1&) noexcept;
int32_t entity_at(uint32_t, SunwardEntitySnapshotV1&) noexcept;
}
