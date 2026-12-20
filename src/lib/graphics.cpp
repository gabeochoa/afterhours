// Graphics and the backend under it. Sokol on Apple is Objective-C++ and
// has its own unit below; none and PSX have no graphics API, so this
// compiles to nothing for them rather than the glue learning a condition.

#include "../config.h"

#if defined(AFTER_HOURS_USE_RAYLIB) ||                                         \
    (defined(AFTER_HOURS_SOKOL) && !defined(__APPLE__))
#include "../graphics_impl.h"
#endif
