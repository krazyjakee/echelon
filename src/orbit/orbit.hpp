#pragma once
#include "core/config.hpp"

namespace echelon::orbit {

// Serve Conviction's launcher API (ubiorbitapi_r2.dll) in process so the game
// starts without Ubisoft Connect. Saves are kept under %APPDATA%\Echelon.
void install(const Config& cfg);

}
