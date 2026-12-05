#pragma once
#include "sunward_script_hook.h"

namespace sunward::status_overlay {

struct Settings;

// Starts the non-interactive in-game "Script Hook VI / version / LOADED" chip.
// Returns false if the overlay worker/window cannot be created immediately.
// Prepared settings come from the host's adjacent-DLL configuration. Standalone
// callers may omit them and read game_directory/ScriptHookVI.ini once. The optional
// reader is called only on the overlay worker; it must support worker reads
// and remain valid until stop() returns. A disabled overlay is a healthy state.
bool start(SunwardGetStatsFn reader = nullptr,
    const wchar_t* game_directory = nullptr, const Settings* settings = nullptr) noexcept;

// Cheap health check used by the game Tick path. Restarts a dead overlay worker
// with throttling and without blocking the game thread. An explicit stop()
// disables recovery; only a subsequent start() enables it again.
bool ensure() noexcept;

// Last Win32 error observed while creating or recovering the overlay worker.
unsigned long last_error() noexcept;

// Hides and joins the overlay thread before the host DLL can be unloaded.
void stop() noexcept;

} // namespace sunward::status_overlay
