#pragma once
#include "sunward_gameplay.h"
namespace sunward::host::gameplay {
void reset() noexcept;
bool available() noexcept;
int32_t query(void*, const wchar_t*, uint32_t, uint32_t, void*, uint32_t) noexcept;
int32_t read_entity(SunwardEntityHandleV1, SunwardEntitySnapshotV1&) noexcept;
int32_t read_player(SunwardEntitySnapshotV1&) noexcept;
int32_t read_world(SunwardWorldSnapshotV1&) noexcept;
int32_t entity_at(uint32_t, SunwardEntitySnapshotV1&) noexcept;
}
