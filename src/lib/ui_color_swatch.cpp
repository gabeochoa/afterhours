// Colour swatches and the popover colour editor.
//
// Guarded, because the hex field is a text_input and text_input includes
// graphics.h for its clock, which the none and PSX backends have no API
// for. A game on those backends could not include color_swatch.h before
// this unit existed either; the clock seam is what changes that, and then
// this guard goes.

#include "../config.h"

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../plugins/ui/color_swatch_impl.h"
#endif
