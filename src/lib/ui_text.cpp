// Graphemes, wrap, ellipsis and selection geometry.

#include "../config.h"

// Text reaches the font helper without going through graphics.h, and
// the sokol font helper's state names sokol_gfx types.
#ifdef AFTER_HOURS_SOKOL
#include <sokol/sokol_gfx.h>
#endif

#include "../plugins/ui/text_selection_impl.h"
#include "../plugins/ui/text_units_impl.h"
