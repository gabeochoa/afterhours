// The second file. It includes the backend header and the drawing helpers
// exactly the way a game's second source file would, with no arrangement
// with multi_tu_test.cpp about who goes first.
#include "multi_tu_probe.h"

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/context.h>
#include <afterhours/src/plugins/ui/component_config.h>

namespace g = afterhours::graphics;

struct MultiTuComponent : afterhours::BaseComponent {
  int value = 0;
};

void multi_tu_second_write_state() {
  g::render_scale() = 3;
  afterhours::capture::enable();
  afterhours::capture::clear();
  afterhours::capture::record("multi_tu_second", RectangleType{1, 2, 3, 4},
                              ColorType{9, 8, 7, 255});
  afterhours::capture::disable();
  g::record_shader_failure("multi_tu", "", "<memory>", "written by file two");
  afterhours::ui::imm::default_component_size = Vector2Type{321.f, 45.f};
#ifdef AFTER_HOURS_USE_RAYLIB
  raylib::texShapes.width = 17;
#endif
  afterhours::EntityHelper::createEntity().addComponent<MultiTuComponent>();
  afterhours::EntityHelper::merge_entity_arrays();
}

MultiTuProbe multi_tu_second_probe() {
  MultiTuProbe p;
  p.init_fn = reinterpret_cast<const void *>(g::get_backend().init);
  p.render_texture = &g::get_render_texture();
  p.named_colour = &afterhours::colors::pacific_blue;
  p.default_size = &afterhours::ui::imm::default_component_size;
#ifdef AFTER_HOURS_USE_RAYLIB
  p.shapes_texture = &raylib::texShapes;
  p.render_width = g::get_render_texture().texture.width;
  p.render_height = g::get_render_texture().texture.height;
#else
  p.render_width = g::get_render_texture().width;
  p.render_height = g::get_render_texture().height;
#endif
  p.frame_count = g::get_frame_count();
  p.render_scale = g::render_scale();
  p.context_epoch = g::context_epoch();
  p.component_id = afterhours::components::get_type_id<MultiTuComponent>();
  p.headless = g::is_headless();
  return p;
}
