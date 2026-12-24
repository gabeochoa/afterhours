#include "../config.h"

// Text reaches the sokol font helper without graphics.h, and its state names sokol_gfx types.
#ifdef AFTER_HOURS_SOKOL
#include <sokol/sokol_gfx.h>
#endif

#include "../plugins/ui/text_selection_impl.h"
#include "../plugins/ui/text_units_impl.h"
