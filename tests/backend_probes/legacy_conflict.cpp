// Must NOT compile: a target that grew a real backend while the migration
// flag stayed in shared flags hears about it here.
#define AFTER_HOURS_LEGACY_RAYLIB_DEFAULT
#define AFTER_HOURS_USE_NONE
#include <afterhours/src/config.h>
int main() { return 0; }
