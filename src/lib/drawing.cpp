// Backend drawing and the common gradient, strip and spline bodies over
// it. Sokol on Apple is Objective-C++ and has its own unit below; every
// other config, sokol on Windows and the web included, is this one. The
// guard is the config's, not the build glue's, so the manifest needs no
// condition column.

#include "../config.h"

#if !(defined(AFTER_HOURS_SOKOL) && defined(__APPLE__))
#include "../drawing_helpers_impl.h"
#endif
