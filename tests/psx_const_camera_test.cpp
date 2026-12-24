// The psx backend's half of const_camera_test. There's no GPU to draw
// with here, so this pins the signatures and checks the draws still reach
// the capture list through a const camera.

#define AFTER_HOURS_USE_PSX
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include <cstdio>
#include <type_traits>

#include "../src/drawing_helpers.h"
#include "../src/drawing_helpers_3d.h"

using namespace afterhours;

static_assert(std::is_invocable_v<decltype(&begin_3d), const Camera3D &>);
static_assert(std::is_constructible_v<ScopedMode3D, const Camera3D &>);
static_assert(std::is_invocable_v<decltype(&draw_billboard), const Camera3D &,
                                  TextureType, Vector3Type, float, Color>);

int main() {
  int checks = 0, failures = 0;
  const auto check = [&](bool cond, const char *what) {
    checks++;
    if (!cond) {
      failures++;
      std::printf("  FAIL: %s\n", what);
    }
  };
  const Camera3D cam{{4, 3, 7}, {0, 0, 0}, {0, 1, 0}, 45,
                     camera::PERSPECTIVE};
  capture::enable();
  capture::clear();
  {
    ScopedMode3D scope(cam);
    draw_cube({0, 0, 0}, 1, 1, 1, Color{235, 45, 45, 255});
    draw_billboard(cam, TextureType{}, {1, 0, 0}, 1.f,
                   Color{255, 255, 255, 255});
  }
  begin_3d(cam);
  draw_sphere({0, 0, 0}, 1, Color{45, 110, 235, 255});
  end_3d();
  int cubes = 0, billboards = 0, spheres = 0;
  for (const auto &c : capture::calls()) {
    cubes += c.op == "cube";
    billboards += c.op == "billboard";
    spheres += c.op == "sphere";
  }
  check(cubes == 1 && billboards == 1 && spheres == 1,
        "draws through a const camera reach the capture list");
  check(cam.position.x == 4.f, "the camera wasn't touched");
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
