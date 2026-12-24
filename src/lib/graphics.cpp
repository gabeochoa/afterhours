// Empty for none/PSX and sokol-Apple; config guards, not glue.

#include "../config.h"

#if defined(AFTER_HOURS_USE_RAYLIB) ||                                         \
    (defined(AFTER_HOURS_SOKOL) && !defined(__APPLE__))
#include "../graphics_impl.h"
#endif
