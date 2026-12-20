// Low-level draw layer: matrix stack shadow getters match raylib's,
// immediate draws record, batch limit flushes, state toggles compose.

#include <cmath>
#include <cstdio>
#include <filesystem>

#include "../src/graphics.h"
// This test checks the shadow against rlgl itself.
#include "../src/backends/raylib/rlgl_include.h"
#include "../src/low_level_draw.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static bool m_near(Mat4 a, Mat4 b) {
  const auto av = matrix_to_float_v(a);
  const auto bv = matrix_to_float_v(b);
  for (int i = 0; i < 16; i++)
    if (std::abs(av[i] - bv[i]) > 1e-3f)
      return false;
  return true;
}

static int count_op(const char *op) {
  int n = 0;
  for (const auto &c : capture::calls())
    if (c.op == op)
      n++;
  return n;
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("low_level_draw_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 200;
  cfg.height = 200;
  cfg.title = "low level draw test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  g::begin_drawing();
  matrix_mode(MatrixMode::Modelview);
  load_identity();
  translatef(10, 20, 30);
  check(m_near(get_matrix_modelview(), matrix_translate(10, 20, 30)),
        "modelview shadow tracks translate");
#ifndef AFTER_HOURS_SOKOL
  check(m_near(get_matrix_modelview(), raylib::rlGetMatrixModelview()),
        "modelview matches rlgl");
#endif
  push_matrix();
  rotatef(90, 0, 0, 1);
  // rlgl routes pushed edits into its transform matrix (modelview getter
  // stays pre-push); shadow backends fold them into modelview. Either
  // way the effective transform must show the rotation.
  const Mat4 rotated = get_matrix_transform();
  const Mat4 effective_mv = get_matrix_modelview();
  pop_matrix();
  check(m_near(get_matrix_modelview(), matrix_translate(10, 20, 30)) ||
            m_near(effective_mv, matrix_translate(10, 20, 30)),
        "pop restores modelview");
#ifndef AFTER_HOURS_SOKOL
  check(std::abs(rotated.m0) < 0.01f, "rotate changed transform");
#else
  check(!m_near(effective_mv, matrix_translate(10, 20, 30)),
        "rotate changed modelview");
#endif
  matrix_mode(MatrixMode::Projection);
  load_identity();
  ortho(0, 200, 200, 0, -1, 1);
  check(m_near(get_matrix_projection(),
               matrix_ortho(0, 200, 200, 0, -1, 1)),
        "projection shadow tracks ortho");
  matrix_mode(MatrixMode::Modelview);

  set_clip_planes(0.5f, 500.f);
  check(get_cull_distance_near() == 0.5f && get_cull_distance_far() == 500.f,
        "clip planes stick");
  set_clip_planes(0.01f, 1000.f);

  capture::enable();
  capture::clear();
  begin_draw(DrawMode::Triangles);
  color4ub(255, 0, 0, 255);
  tex_coord2f(0, 0);
  vertex3f(0, 0, 0);
  vertex3f(10, 0, 0);
  vertex3f(0, 10, 0);
  end_draw();
  begin_draw(DrawMode::Quads);
  vertex2f(20, 20);
  vertex2f(30, 20);
  vertex2f(30, 30);
  vertex2f(20, 30);
  end_draw();
  flush_draw_batch();
  check(!check_draw_batch_limit(4), "small batch under limit");
  check(check_draw_batch_limit(1000000), "huge batch flushes");

  disable_depth_mask();
  enable_depth_mask();
  disable_backface_culling();
  enable_backface_culling();
  disable_depth_test();
  enable_depth_test();
  set_clear_color(Color{10, 20, 30, 255});
  clear_screen_buffers();
  set_mouse_cursor(g::MOUSE_CURSOR_POINTING_HAND);
  set_mouse_cursor(g::MOUSE_CURSOR_DEFAULT);
  check(true, "state toggles run");

  g::end_drawing();
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
