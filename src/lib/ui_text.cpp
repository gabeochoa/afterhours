#include "../config.h"

// The sokol font helper names sokol_gfx types; text skips graphics.h.
#ifdef AFTER_HOURS_SOKOL
#include <sokol/sokol_gfx.h>
#endif

#include "../plugins/ui/text_selection_impl.h"
#include "../plugins/ui/text_units_impl.h"
