// Headless: tests the callback, not the macOS zoom (needs a window).

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cstdio>

namespace g = afterhours::graphics;
namespace md = afterhours::graphics::metal_detail;
using afterhours::Color;

static int checks = 0;
static int failures = 0;

static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

static bool centre_is(Color want) {
  const auto capture =
      afterhours::capture_render_texture_rgba(g::get_render_texture());
  if (!capture)
    return false;
  const std::size_t at =
      (static_cast<std::size_t>(capture->height / 2) * capture->width +
       capture->width / 2) *
      4;
  const auto near = [](int a, int b) { return a > b - 8 && a < b + 8; };
  return near(capture->pixels[at], want.r) &&
         near(capture->pixels[at + 1], want.g) &&
         near(capture->pixels[at + 2], want.b);
}

static void fill(Color color) {
  afterhours::draw_rectangle(RectangleType{0, 0, 64, 48}, color);
}

int main() {
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 64;
  config.height = 48;
  config.title = "nested frame test";
  if (!g::init(config)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  check(g::frame_refusals().total() == 0, "nothing refused yet");

  int frames = 0;
  md::g_on_demand = true;
  md::g_frame_fn = [&] {
    frames++;
    if (frames == 1) {
      afterhours::frame_loop::request_frame();
      md::sokol_frame_cb();
    }
  };
  afterhours::frame_loop::request_frame();
  md::sokol_frame_cb();
  check(frames == 1, "the nested callback did not run a second frame");
  check(g::frame_refusals().frame_callback == 1, "and it was counted");
  check(afterhours::frame_loop::frame_requested(),
        "the refused callback spent no frame request");
  md::sokol_frame_cb();
  check(frames == 2, "the next callback draws, on the request that survived");
  md::g_on_demand = false;

  md::g_frame_fn = [&] {
    frames++;
    fill(Color{255, 0, 0, 255});
  };
  g::begin_drawing();
  fill(Color{0, 255, 0, 255});
  md::sokol_frame_cb();
  check(frames == 2, "no frame ran inside the open pass");
  check(g::frame_refusals().frame_callback == 2, "that refusal counted too");
  g::end_drawing();
  check(centre_is(Color{0, 255, 0, 255}),
        "the outer frame is what presented, whole");
  md::g_frame_fn = nullptr;

  g::begin_frame();
  fill(Color{0, 0, 255, 255});
  g::begin_drawing();
  check(g::frame_refusals().begin_drawing == 0,
        "the same headless pass asked for twice is not a second pass");
  g::end_drawing();
  check(centre_is(Color{0, 0, 255, 255}), "and it presented once");

  auto other = afterhours::load_render_texture(24, 24);
  afterhours::begin_texture_mode(other);
  const auto frame_index = md::g_frame_index;
  g::begin_drawing();
  check(g::frame_refusals().begin_drawing == 1, "the second pass was refused");
  check(md::g_frame_index == frame_index,
        "a refused pass is not a frame that started");
  check(md::g_pass_active &&
            md::g_active_rt_color_view_id == other.color_view_id,
        "the first pass is still the open one");
  afterhours::end_texture_mode();
  afterhours::unload_render_texture(other);

  auto child = afterhours::load_render_texture(24, 24);
  g::begin_frame();
  fill(Color{0, 255, 0, 255});
  afterhours::begin_texture_mode(child);
  afterhours::draw_rectangle(RectangleType{0, 0, 24, 24},
                             Color{255, 0, 0, 255});
  afterhours::end_texture_mode();
  g::end_frame();
  check(g::frame_refusals().total() == 3,
        "switching to a render texture refused nothing");
  afterhours::unload_render_texture(child);

  g::begin_frame();
  fill(Color{255, 255, 0, 255});
  g::end_frame();
  check(centre_is(Color{255, 255, 0, 255}), "the next frame draws normally");
  check(!md::g_frame_running && !md::g_pass_active, "nothing is left running");

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
