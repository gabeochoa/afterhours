#define AFTER_HOURS_LEGACY_RAYLIB_DEFAULT
#include <afterhours/src/backend_required.h>
#ifndef AFTER_HOURS_USE_RAYLIB
#error "legacy opt-in did not select raylib"
#endif
static_assert(AFTER_HOURS_HAS_BACKEND == 1);
