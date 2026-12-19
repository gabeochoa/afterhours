// A shader pointer, a blend mode, a camera, and a Config, without any
// backend drawing body. ui/components.h is in the TU on purpose: it was
// the header paying for drawing_helpers.h to name the first two.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/blend.h>
#include <afterhours/src/graphics_types.h>
#include <afterhours/src/plugins/ui/components.h>
#include <afterhours/src/plugins/ui/context.h>

#include <cstdio>
#include <type_traits>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

int main() {
  graphics::Config config;
  config.width = 640;
  config.height = 360;
  config.title = "types";
  CHECK(config.display == graphics::DisplayMode::Windowed);
  CHECK(config.width == 640 && config.hidpi_scale == 2);
  CHECK(graphics::render_scale() == 1);
  CHECK(graphics::get_cursor_mode() == graphics::CursorMode::Free);

  graphics::ShaderType shader{7};
  ui::HasShader has_shader;
  has_shader.shader = &shader;
  CHECK(has_shader.shader->id == 7);

  ui::HasBlend has_blend;
  CHECK(has_blend.mode == blend::Mode::Alpha);
  has_blend.mode = blend::Mode::Additive;
  CHECK(blend::mode_from_int(1) == has_blend.mode);
  CHECK(blend::Separate::multiply_preserving_alpha().dst_alpha ==
        blend::Factor::One);

  graphics::RenderTextureType target;
  (void)target;
  graphics::Camera2D camera{{10.f, 20.f}, {30.f, 40.f}, 15.f, 2.f};
  CHECK(camera.offset.x == 10.f && camera.target.y == 40.f);
  CHECK(camera.rotation == 15.f && camera.zoom == 2.f);

  static_assert(ColorLike<ColorType>);
  static_assert(std::is_same_v<decltype(has_shader.shader),
                               graphics::ShaderType *>);

  // Context was the other drawing_helpers.h passenger.
  ui::UIContext<ui::DefaultAction> context;
  context.screen_width = 640.f;
  CHECK(context.screen_width == 640.f);

  std::printf("graphics_types_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
