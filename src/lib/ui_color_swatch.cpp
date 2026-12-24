// Guarded: hex text_input needs graphics.h clock (none/PSX have none).

#include "../config.h"

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../plugins/ui/color_swatch_impl.h"
#endif
