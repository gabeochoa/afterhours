
#pragma once

#include "backend_required.h"

#ifdef AFTER_HOURS_USE_RAYLIB
#include "backends/raylib/font_helper.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "backends/sokol/font_helper.h"
#elif defined(AFTER_HOURS_USE_PSX)
#include "backends/psx/font_helper.h"
#elif defined(AFTER_HOURS_USE_NONE)
#include "backends/none/font_helper.h"
#endif
