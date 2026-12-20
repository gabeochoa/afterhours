#pragma once

// rlgl, in the raylib namespace, for the bodies that call it.
//
// raylib.h is a type header here -- Rectangle, Texture2D and Font are in
// public layouts -- so graphics_common.h includes it. rlgl.h is not: it is
// the immediate-mode GL surface underneath the drawing and backend bodies,
// and a game unit that draws a rectangle has no business parsing it. The
// bodies include this instead, and so should anything else that still
// calls rl* directly.
//
// The two spellings are the two installs graphics_common.h already knows
// about. raylib.h first either way: it defines the RL_*_TYPE macros that
// keep rlgl.h's own Matrix, Vector and Color typedefs from redefining
// them, and both headers are guarded, so including this twice costs
// nothing.

#include "../../graphics_common.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#if defined(__has_include)
#if __has_include(<rlgl.h>)
namespace raylib {
#include <rlgl.h>
} // namespace raylib
#elif __has_include("raylib/rlgl.h")
namespace raylib {
#include "raylib/rlgl.h"
} // namespace raylib
#else
#error "rlgl.h not found"
#endif
#else
namespace raylib {
#include <rlgl.h>
} // namespace raylib
#endif
#endif
