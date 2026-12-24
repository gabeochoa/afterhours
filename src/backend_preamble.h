#pragma once

// The rl.h every raylib game was carrying its own copy of.
//
// Include this first, before any other afterhours header, and a game gets
// the four things that have to happen in the right order or not at all:
// MAGIC_ENUM_RANGE_MAX raised before magic_enum reads it, the OpenGL
// deprecation defines in place before GLFW pulls in <OpenGL/gl.h>, GLFW
// itself, and raylib wrapped in namespace raylib with its C warnings
// silenced on the way through. Nothing in the library includes this file,
// so a build that doesn't ask for it is exactly as it was.
//
// The backend is still yours to choose. Select it the way you already do,
// usually -DAFTER_HOURS_USE_RAYLIB in your makefile, and this header reads
// that choice through config.h rather than making one for you. On sokol,
// none or PSX there is no raylib and no GLFW to arrange, so all that's left
// is the magic_enum range, which those games want anyway: their key codes
// run past magic_enum's default ceiling too.
//
// GLFW is taken when it's on the include path and skipped when it isn't,
// because plenty of raylib builds never link it directly and CI here
// doesn't install it. AFTERHOURS_PREAMBLE_HAS_GLFW says which happened. A
// game that actually calls GLFW should define
// AFTERHOURS_PREAMBLE_REQUIRE_GLFW first, so a missing header is one clear
// error here instead of a page of undeclared glfw* names later.

#if defined(RAYLIB_H) || defined(NEARGYE_MAGIC_ENUM_HPP)
#error "backend_preamble.h has to come first: raylib or magic_enum is already included, so the namespace wrap and the enum range can't take effect"
#endif

#ifndef MAGIC_ENUM_RANGE_MAX
// Raylib's keys run to 348 and the keyboard codes in key_codes.h match
// them, while magic_enum stops at 128 by default and answers an empty name
// past it. 400 covers the codes with room for a game enum that starts
// where they end.
#define MAGIC_ENUM_RANGE_MAX 400
#endif

#include "config.h"

#ifdef AFTER_HOURS_USE_RAYLIB

// Before GLFW, which includes <OpenGL/gl.h> on macOS. Guarded, because a
// makefile that already passes these shouldn't get a redefinition back.
#ifndef GL_SILENCE_DEPRECATION
#define GL_SILENCE_DEPRECATION
#endif
#ifndef GL_DO_NOT_WARN_IF_MULTI_GL_VERSION_HEADERS_INCLUDED
#define GL_DO_NOT_WARN_IF_MULTI_GL_VERSION_HEADERS_INCLUDED
#endif

// Silence the C headers and only the C headers. The pragma is popped
// before this file ends, so afterhours and game code below it still answer
// to whatever warnings the game turned on.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wpedantic"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif

#if defined(__has_include) && __has_include(<GLFW/glfw3.h>)
#include <GLFW/glfw3.h>
#define AFTERHOURS_PREAMBLE_HAS_GLFW 1
#elif defined(AFTERHOURS_PREAMBLE_REQUIRE_GLFW)
#error "AFTERHOURS_PREAMBLE_REQUIRE_GLFW is set, but <GLFW/glfw3.h> isn't on the include path"
#else
#define AFTERHOURS_PREAMBLE_HAS_GLFW 0
#endif

namespace raylib {
// raylib.h first: it defines RL_*_TYPE, which keeps rlgl.h's own
// Matrix/Vector/Color typedefs from redefining them. This is the same pair
// in the same order the backend headers include, so their include guards
// find the work already done.
#include <raylib.h>
#include <rlgl.h>
} // namespace raylib

#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#else
#define AFTERHOURS_PREAMBLE_HAS_GLFW 0
#endif
