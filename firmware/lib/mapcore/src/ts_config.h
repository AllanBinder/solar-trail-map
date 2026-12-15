// Pulls in the project's include/config.h by relative path. A plain
// #include "ts_config.h" from a PlatformIO library can resolve to another
// config.h on the framework include path, so mapcore and src/ use this.
#pragma once

#include "../../../include/config.h"
