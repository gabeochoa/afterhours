// stb once: raylib's lib, sokol impl unit, or this (none/psx).

#include "../config.h"

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_SOKOL)
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>
#endif
