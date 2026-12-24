#pragma once

// Include first; backend macro stays the caller's choice.
#if defined(RAYLIB_H) || defined(NEARGYE_MAGIC_ENUM_HPP)
#error "backend_preamble.h has to come first: raylib or magic_enum is already included, so the namespace wrap and the enum range can't take effect"
#endif

#ifndef MAGIC_ENUM_RANGE_MAX
#define MAGIC_ENUM_RANGE_MAX 400
#endif

#include "config.h"

#ifdef AFTER_HOURS_USE_RAYLIB

#ifndef GL_SILENCE_DEPRECATION
#define GL_SILENCE_DEPRECATION
#endif
#ifndef GL_DO_NOT_WARN_IF_MULTI_GL_VERSION_HEADERS_INCLUDED
#define GL_DO_NOT_WARN_IF_MULTI_GL_VERSION_HEADERS_INCLUDED
#endif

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
