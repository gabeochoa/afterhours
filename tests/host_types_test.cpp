// A rectangle, a capture buffer, and low level draw state, with no ECS.
// The host also replaces Vector2Type before any afterhours header, which
// is the contract host_types.h has to keep now that config.h arrives
// first.

#define AFTER_HOURS_USE_NONE 1

struct HostVec2 {
  float x;
  float y;
};
#define Vector2Type HostVec2

#include <afterhours/src/capture.h>
#include <afterhours/src/host_types.h>
#include <afterhours/src/low_level_state.h>
#include <afterhours/src/rect.h>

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

static_assert(std::is_same_v<Vector2Type, HostVec2>);
static_assert(distance_sq(HostVec2{0.f, 0.f}, HostVec2{3.f, 4.f}) == 25.f);

int main() {
  const RectangleType panel{10.f, 20.f, 100.f, 50.f};
  const RectangleType inner = rect::pad(panel, 5.f);
  CHECK(inner.x == 15.f && inner.y == 25.f);
  CHECK(inner.width == 90.f && inner.height == 40.f);
  CHECK(rect::center(panel).x == 60.f);
  CHECK(rect::contains(panel, HostVec2{60.f, 45.f}));
  CHECK(rect::intersection(panel, RectangleType{60.f, 20.f, 100.f, 50.f})
            .width == 50.f);

  capture::enable();
  capture::clear();
  {
    capture::Scope scope(3, 2);
    capture::record("rect", panel, ColorType{1, 2, 3, 4});
  }
  CHECK(capture::calls().size() == 1);
  CHECK(capture::calls()[0].entity_id == 3);
  CHECK(capture::calls()[0].layer == 2);
  capture::disable();

  CHECK(DrawMode::Triangles != DrawMode::Lines);
  CHECK(detail_lowlevel::state().mode == MatrixMode::Modelview);
  CHECK(detail_lowlevel::state().current().m0 == 1.f);
  CHECK(PI > 3.14f && DEG2RAD > 0.f);

  std::printf("host_types_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
