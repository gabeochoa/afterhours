// Empty on none and PSX: modal.h pulls in text_input, which needs graphics.h.
#include "../config.h"

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../plugins/modal_impl.h"
#endif
