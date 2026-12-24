// sokol_view_model_depth_test.cpp
// The honest half of the view-model pass. sokol_gfx clears depth only in a
// pass action, and this backend draws a frame as one pass whose
// attachments it doesn't keep around to reopen, so clear_depth has to
// refuse out loud. A pass that quietly shared the world's depth would
// look exactly like the bug it was meant to fix.

#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/low_level_draw.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 128;
  cfg.height = 128;
  cfg.title = "sokol view model depth test";
  if (!graphics::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  static std::vector<std::string> lines;
  log_sink_fn = [](const char *level, const char *message) {
    lines.emplace_back(std::string(level) + " " + message);
  };
  graphics::begin_drawing();
  Camera3D world{};
  world.position = {0, 0, 0};
  world.target = {0, 0, -1};
  world.up = {0, 1, 0};
  world.fovy = 55.f;
  world.projection = camera::PERSPECTIVE;
  begin_3d(world);
  draw_cube(Vector3Type{0, 0, -1.2f}, 3.f, 2.f, 0.3f, Color{140, 110, 90, 255});
  end_3d();

  Camera3D hand = world;
  hand.fovy = 34.f;
  bool independent = true;
  {
    ScopedViewModel pass(hand);
    independent = pass.independent_depth;
    // The model still draws; it just isn't promised its own depth.
    draw_sphere(Vector3Type{0.3f, -0.1f, -3.f}, 0.35f, Color{176, 96, 48, 255});
  }
  check(!independent, "the pass reports it couldn't clear depth");
  check(!clear_depth(), "clear_depth refuses rather than pretending");
  int warnings = 0;
  for (const auto &l : lines)
    if (l.find("sokol can't clear depth mid-pass") != std::string::npos)
      warnings++;
  check(warnings == 1, "and it warns once, not once a frame");
  graphics::end_drawing();
  log_sink_fn = nullptr;
  graphics::shutdown();
  printf("sokol_view_model_depth_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
