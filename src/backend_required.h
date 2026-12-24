#pragma once

// Implementation headers only; in config.h this would force ah.h to choose.
#include "config.h"

#if !AFTER_HOURS_HAS_BACKEND
#error "afterhours: this header needs a backend and this translation unit selected none. Define one before including any afterhours header (or with -D): AFTER_HOURS_USE_RAYLIB, AFTER_HOURS_USE_SOKOL, AFTER_HOURS_USE_NONE (records draw calls; for tests and units that link no graphics), or AFTER_HOURS_USE_PSX. If this target relied on raylib being the old silent default, AFTER_HOURS_USE_RAYLIB is the one-line fix; AFTER_HOURS_LEGACY_RAYLIB_DEFAULT restores the old guess while a build is migrated."
#endif
