#pragma once

// Included by the headers that must pick a backend implementation: drawing,
// fonts and 3D drawing. Everything reachable through them -- the UI plugin
// included -- therefore names its backend or stops here, once, with the
// choices in the message. Backend-free headers do not include this, so a
// pure ECS unit still needs no graphics macro at all.
//
// This is deliberately not in config.h. An error there would make ah.h
// itself require a graphics choice, and the fix for a unit that links no
// graphics would be to lie about one.

#include "config.h"

#if !AFTER_HOURS_HAS_BACKEND
#error "afterhours: this header needs a backend and this translation unit selected none. Define one before including any afterhours header (or with -D): AFTER_HOURS_USE_RAYLIB, AFTER_HOURS_USE_SOKOL, AFTER_HOURS_USE_NONE (records draw calls; for tests and units that link no graphics), or AFTER_HOURS_USE_PSX. If this target relied on raylib being the old silent default, AFTER_HOURS_USE_RAYLIB is the one-line fix; AFTER_HOURS_LEGACY_RAYLIB_DEFAULT restores the old guess while a build is migrated."
#endif
