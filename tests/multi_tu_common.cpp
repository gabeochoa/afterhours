// The third file, which takes the cheaper door. graphics_common.h parses no
// backend, and it still has to reach the backend the other two files
// registered, because that's the arrangement rockbottom's shim relied on.
#include "multi_tu_probe.h"

#include <afterhours/src/graphics_common.h>

namespace g = afterhours::graphics;

void multi_tu_common_write_state() {
  g::bump_context_epoch();
  g::bump_context_epoch();
  g::cursor_mode_state() = g::CursorMode::Hidden;
}

MultiTuProbe multi_tu_common_probe() {
  MultiTuProbe p;
  p.init_fn = reinterpret_cast<const void *>(g::get_backend().init);
  p.render_texture = &g::get_render_texture();
#ifdef AFTER_HOURS_USE_RAYLIB
  p.render_width = g::get_render_texture().texture.width;
  p.render_height = g::get_render_texture().texture.height;
#else
  p.render_width = g::get_render_texture().width;
  p.render_height = g::get_render_texture().height;
#endif
  p.frame_count = g::get_frame_count();
  p.render_scale = g::render_scale();
  p.context_epoch = g::context_epoch();
  p.headless = g::is_headless();
  return p;
}
