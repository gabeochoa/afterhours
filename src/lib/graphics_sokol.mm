// Sokol graphics on Apple, where the backend is Objective-C++. Skipped
// where the target is not Apple and empty for another backend on a Mac.
//
// It is not the SOKOL_IMPL unit. Sokol, fontstash, stb and the Metal
// readback that touches sokol's internals are still the one translation
// unit a sokol game already compiles; this is afterhours' backend over
// their declarations.

#include "../config.h"

#if defined(AFTER_HOURS_SOKOL) && defined(__APPLE__)
#include "../graphics_impl.h"
#endif
