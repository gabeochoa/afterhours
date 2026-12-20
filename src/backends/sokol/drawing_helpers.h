#pragma once

// This backend's drawing surface is draw_api.h, declared once for all
// four backends. Its sokol_gl, shader and texture bodies are in
// drawing_helpers_impl.h: included here header-only, and one library
// unit under AH_COMPILED. The path stays because tests and games include
// it directly to say which backend they are rendering with.

#include "../../draw_api.h"

#ifndef AH_COMPILED
#include "drawing_helpers_impl.h"
#endif
