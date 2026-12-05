#pragma once
#include <sunward_script_hook.h>
namespace sunward::sdk {
// Value owns its data. It is valid only on success; inspect code on failure.
// These convenience results do not alter any C ABI layout.
template<class T>
struct Result {
    int32_t code=SUNWARD_NOT_READY;
    T value{};
    explicit operator bool() const noexcept {return code==SUNWARD_OK;}
};
}
