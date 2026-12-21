// The Hanabi unit-test shape: UI-adjacent headers, no graphics linked, the
// choice written down. This is the unit the silent raylib default broke.
#define AFTER_HOURS_USE_NONE
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/font_helper.h>
static_assert(AFTER_HOURS_HAS_BACKEND == 1);
#ifndef AFTER_HOURS_BACKEND_NONE
#error "none should still be the recording backend"
#endif
int main() { return 0; }
