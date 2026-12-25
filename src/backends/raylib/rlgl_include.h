#pragma once

// raylib.h first: RL_*_TYPE guards.

#include "../../graphics_common.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#if defined(__has_include)
#if __has_include(<rlgl.h>)
namespace raylib {
#include <rlgl.h>
}
#elif __has_include("raylib/rlgl.h")
namespace raylib {
#include "raylib/rlgl.h"
}
#else
#error "rlgl.h not found"
#endif
#else
namespace raylib {
#include <rlgl.h>
}
#endif
#endif
