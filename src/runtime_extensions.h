#pragma once
#include "host_internal.h"
#include <string_view>
#include <utility>
namespace sunward::host::extensions {
// Registration and dispatch are owner-thread only. The API boundary
// establishes the current module and Init phase before registration.
int32_t subscribe(Module*,uint32_t,SunwardRuntimeEventFn,void*);
int32_t register_command(Module*,const wchar_t*,const wchar_t*,SunwardConsoleCommandFn,void*);
void revoke(Module*) noexcept;
void reset() noexcept;
void frame(uint64_t,double) noexcept;
void frame_end(uint64_t,double) noexcept;
void stopping() noexcept;
void dispatch_commands() noexcept;
// UI worker receives no module pointers or native callbacks.
std::vector<std::pair<std::wstring,std::wstring>> commands() noexcept;
int32_t submit(std::wstring_view line) noexcept;
std::vector<std::wstring> take_replies() noexcept;
}
