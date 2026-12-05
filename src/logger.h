#pragma once
#include <filesystem>
#include "sunward_script_hook.h"
namespace sunward::log {
void open(const std::filesystem::path& game_root);
void close();
void __cdecl message(const wchar_t* text);
void record(const SunwardModuleInfoV1& info,const wchar_t* reason);
}