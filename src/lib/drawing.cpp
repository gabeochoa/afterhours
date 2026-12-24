// All configs except sokol-on-Apple; config guards, not glue.

#include "../config.h"

#if !(defined(AFTER_HOURS_SOKOL) && defined(__APPLE__))
#include "../drawing_helpers_impl.h"
#endif
