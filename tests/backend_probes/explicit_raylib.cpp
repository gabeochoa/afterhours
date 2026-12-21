// An explicit choice needs no legacy flag beside it. Config only: the raylib
// headers themselves are every raylib test's job, not this probe's.
#define AFTER_HOURS_USE_RAYLIB
#include <afterhours/src/backend_required.h>
static_assert(AFTER_HOURS_HAS_BACKEND == 1);
int main() { return 0; }
