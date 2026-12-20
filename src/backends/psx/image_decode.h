#pragma once

#include "../../config.h"

// Header-only, one game unit remembers the macro. In compiled mode
// src/lib/stb_image.cpp is that unit, so the macro is ignored rather
// than producing a second decoder in whichever file still carries it.
#if !defined(AH_COMPILED) && defined(AFTERHOURS_STB_IMAGE_IMPLEMENTATION)
#ifndef STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#endif
#endif

#include <stb/stb_image.h>
#ifdef STB_IMAGE_IMPLEMENTATION
// image_impl.h checks this: stb does not guard its implementation half.
#define AFTER_HOURS_STB_IMAGE_IMPLEMENTATION_INCLUDED
#endif
