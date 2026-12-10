#pragma once
#include "sunward_native_adapter.h"
namespace sunward::host::native_adapter {
void reset() noexcept;
bool readable() noexcept;
bool writable(uint32_t mask) noexcept;
}
