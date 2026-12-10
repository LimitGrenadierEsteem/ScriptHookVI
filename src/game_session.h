#pragma once
#include "sunward_script_hook.h"

namespace sunward::host::game_session {
void publish_identity(SunwardGameIdentityV1 value);
void publish_integration(const SunwardGameIntegrationV1& value);
SunwardGameIntegrationV1 integration();
}
