#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/world_label.h>
#include <afterhours/src/capture.h>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}
static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

static Camera3D cam() {
  Camera3D c{};
  c.position = {0, 0, 0};
  c.target = {0, 0, -1};
  c.up = {0, 1, 0};
  c.fovy = 60.f;
  c.projection = camera::PERSPECTIVE;
  return c;
}

int main() {
  {
    auto p = project_world_label(cam(), {0, 0, -10}, 800, 600, {100, 20});
    check(p.visible, "centre point visible");
    check(near(p.screen.x, 400) && near(p.screen.y, 300), "centre is 400,300");
    check(near(p.distance, 10), "centre distance 10");
    check(near(p.rect.x, 350) && near(p.rect.y, 280), "rect centred above anchor");
  }
  {
    float edge = 10.f * std::tan(30.f * DEG2RAD) * (800.f / 600.f);
    auto p = project_world_label(cam(), {edge, 0, -10}, 800, 600);
    check(p.visible && near(p.screen.x, 800), "right-edge point at x=800");
    auto q = project_world_label(cam(), {-edge, 0, -10}, 800, 600);
    check(q.visible && near(q.screen.x, 0), "left-edge point at x=0");
    auto off = project_world_label(cam(), {edge * 1.5f, 0, -10}, 800, 600);
    check(!off.visible, "past the edge culled");
  }
  {
    check(!project_world_label(cam(), {0, 0, 10}, 800, 600).visible,
          "behind camera culled");
    check(!project_world_label(cam(), {0, 0, 0}, 800, 600).visible,
          "on camera culled");
  }
  {
    check(near(world_label_alpha(5, 20, 60), 1), "inside near is opaque");
    check(near(world_label_alpha(20, 20, 60), 1), "at near is opaque");
    check(near(world_label_alpha(40, 20, 60), 0.5f), "midpoint is half");
    check(near(world_label_alpha(60, 20, 60), 0), "at far is clear");
    check(near(world_label_alpha(90, 20, 60), 0), "past far stays clear");
  }
  {
    capture::clear();
    WorldLabel label;
    label.text = "Soup!";
    label.anchor = {0, 0, -10};
    check(draw_world_label(Font{}, cam(), label, 800, 600), "label drawn");
    check(capture::calls().size() == 1 && capture::calls()[0].text == "Soup!",
          "one text call with the label text");
    capture::clear();
    label.anchor = {0, 0, 10};
    check(!draw_world_label(Font{}, cam(), label, 800, 600), "behind not drawn");
    check(capture::calls().empty(), "no call recorded behind camera");
  }
  {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    check(!project_world_label(cam(), {nan, 0, -10}, 800, 600).visible,
          "NaN anchor culled");
    check(!project_world_label(cam(), {0, 0, -inf}, 800, 600).visible,
          "infinite anchor culled");
    check(world_label_alpha(nan, 20, 60) == 0.f, "NaN distance is clear");
    check(world_label_alpha(10, nan, 60) == 0.f, "NaN fade range is clear");
    capture::clear();
    WorldLabel label;
    label.text = "Soup!";
    label.anchor = {nan, 0, -10};
    check(!draw_world_label(Font{}, cam(), label, 800, 600),
          "NaN label not drawn");
    check(capture::calls().empty(), "no call recorded for a NaN label");
  }
  std::printf("world_label: %d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
