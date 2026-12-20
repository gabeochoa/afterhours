// The one stb_image and stb_image_write implementation, on the
// backends that do not already have one.
//
// Raylib ships stbi_* in its own library, which is why a header-only
// raylib game never defined an implementation macro, and a second copy
// here would be a duplicate symbol the day the linker pulled raylib's
// texture code in. A sokol game has exactly one SOKOL_IMPL unit and
// stb rides it (src/backends/sokol/image_decode.h). What is left is
// none and psx, where header-only games had to remember
// AFTERHOURS_STB_IMAGE_IMPLEMENTATION in one file of their own; in
// compiled mode this unit is that file, and the old macro is ignored
// rather than honoured twice. A psx game therefore gets its decoder
// from the backend group, which its drawing helpers already need.
//
// Every other unit in the library includes stb as declarations only.

#include "../config.h"

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_SOKOL)
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>
#endif
