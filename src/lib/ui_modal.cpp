// The modal panel and dialog presets.
//
// Guarded for the colour swatch's reason: modal.h includes text_input
// for the prompt's field, and text_input includes graphics.h for its
// clock, which the none and PSX backends have no API for. A game on
// those backends could not include modal.h before this unit existed
// either.

#include "../config.h"

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../plugins/modal_impl.h"
#endif
