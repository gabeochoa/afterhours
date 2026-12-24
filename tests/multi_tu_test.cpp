// multi_tu_test.cpp
// Rockbottom Odin 15: the backend header wanted exactly one translation
// unit, or at least its banner said so.
//
// Three files make this program. This one and multi_tu_second.cpp both
// include graphics.h and the drawing helpers, and multi_tu_common.cpp takes
// graphics_common.h alone. Linking is only half the question, because a
// namespace-scope static links perfectly well while handing every file its
// own copy, so most of what's below has one file write state and another
// read it back. sokol_multi_tu_test runs the same three files on Metal,
// where the program also carries the one SOKOL_IMPL unit sokol requires.

#include "multi_tu_probe.h"

#include <cstdio>

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/context.h>
#include <afterhours/src/plugins/ui/component_config.h>

namespace g = afterhours::graphics;

// Identical to the definition in multi_tu_second.cpp, the way a component in
// a game's shared header would be. Two component ids for one type would be
// the worst version of this bug, since queries would just miss.
struct MultiTuComponent : afterhours::BaseComponent {
  int value = 0;
};

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what);
}

int main() {
  printf("Running multi-translation-unit tests...\n");

  // Registration happened once, and all three files see the same backend.
  check(g::get_backend().init != nullptr, "a backend registered itself");
  check(multi_tu_second_probe().init_fn ==
            reinterpret_cast<const void *>(g::get_backend().init),
        "file two sees the same backend init");
  check(multi_tu_common_probe().init_fn ==
            reinterpret_cast<const void *>(g::get_backend().init),
        "so does the file that only included graphics_common.h");

  // File two writes, this file reads. Every one of these would pass the link
  // and fail here if the state had a copy per file.
  multi_tu_second_write_state();
  check(g::render_scale() == 3, "render_scale written in file two");
  check(afterhours::capture::calls().size() == 1 &&
            afterhours::capture::calls()[0].op == "multi_tu_second" &&
            afterhours::capture::calls()[0].rect.width == 3.f,
        "the capture buffer holds file two's draw");
  check(g::shader_failures().size() == 1 &&
            g::shader_failures()[0].name == "multi_tu",
        "the shader failure collector is one collector");
  check(afterhours::ui::imm::default_component_size.x == 321.f &&
            afterhours::ui::imm::default_component_size.y == 45.f,
        "default_component_size set in file two is the size here");
#ifdef AFTER_HOURS_USE_RAYLIB
  check(raylib::texShapes.width == 17, "texShapes is one shapes texture");
#endif
  check(afterhours::EntityHelper::get_entities().size() == 1,
        "the ECS holds the entity file two created");
  check(multi_tu_second_probe().component_id ==
            afterhours::components::get_type_id<MultiTuComponent>(),
        "one component type got one id across files");
  check(afterhours::EntityHelper::get_entities()[0]->has<MultiTuComponent>(),
        "so this file can find file two's component");
  check(multi_tu_second_probe().named_colour ==
            &afterhours::colors::pacific_blue,
        "a named colour has one address");
  check(multi_tu_second_probe().default_size ==
            &afterhours::ui::imm::default_component_size,
        "and so does the default component size");

  // The cheap door writes too.
  const auto epoch_before = g::context_epoch();
  multi_tu_common_write_state();
  check(g::context_epoch() == epoch_before + 2,
        "context_epoch bumped twice through graphics_common.h");
  check(g::cursor_mode_state() == g::CursorMode::Hidden,
        "cursor mode set through graphics_common.h");
  check(multi_tu_common_probe().render_scale == 3,
        "and that file reads what file two wrote");

  // Now a real backend. This file starts it, the others have to find the
  // render texture it made rather than a dummy of their own.
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 128;
  config.height = 64;
  if (!g::init(config)) {
    printf("SKIP: headless init failed, shared-state checks above still ran\n");
  } else {
    g::begin_frame();
    g::end_frame();
    const MultiTuProbe second = multi_tu_second_probe();
    const MultiTuProbe common = multi_tu_common_probe();
    printf("  render texture %p %dx%d, frame %d, files agree: %s/%s\n",
           static_cast<const void *>(&g::get_render_texture()),
           second.render_width, second.render_height, second.frame_count,
           second.render_texture == &g::get_render_texture() ? "yes" : "no",
           common.render_texture == &g::get_render_texture() ? "yes" : "no");
    check(second.render_texture == &g::get_render_texture(),
          "file two gets the render texture this file's init made");
    check(common.render_texture == &g::get_render_texture(),
          "graphics_common.h reaches that same texture, as the shim needed");
    check(second.render_width == 128 && second.render_height == 64 &&
              common.render_width == 128 && common.render_height == 64,
          "both files see its real 128x64 size");
    check(second.headless && common.headless, "both know it's headless");
    check(second.frame_count == 1 && common.frame_count == 1,
          "one frame count, advanced by this file's end_frame");
    g::shutdown();
  }

  printf("multi_tu_test: %d/%d\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
