// Sokol drawing on Apple, where the backend is Objective-C++. This unit
// is skipped where the target is not Apple and compiles to nothing for
// another backend on a Mac, which is the shape docs/compiled_mode.md
// gives a subsystem whose arms have different languages.
//
// It is not the SOKOL_IMPL unit. Sokol, fontstash, stb and the Metal
// readback that touches sokol's internals are still the one translation
// unit a sokol game already compiles; this is afterhours' drawing over
// their declarations.

#include "../config.h"

#if defined(AFTER_HOURS_SOKOL) && defined(__APPLE__)
#include "../drawing_helpers_impl.h"
#endif
