// The migration opt-in fills an empty choice with raylib, exactly as the
// old default did, and passes the backend gate.
#define AFTER_HOURS_LEGACY_RAYLIB_DEFAULT
#include <afterhours/src/backend_required.h>
#ifndef AFTER_HOURS_USE_RAYLIB
#error "legacy opt-in did not select raylib"
#endif
static_assert(AFTER_HOURS_HAS_BACKEND == 1);
int main() { return 0; }
