#pragma once
#include "sunward_gameplay_command_runtime.h"
namespace sunward::host::gameplay_commands {
void reset() noexcept;
void finish_frame(uint64_t frame, bool success) noexcept;
int32_t query(void*, uint32_t, uint32_t, void*, uint32_t) noexcept;
}
