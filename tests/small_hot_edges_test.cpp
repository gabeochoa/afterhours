// Four small edges, one TU. A sprite timer wants the animation clock, draw
// state wants an identity matrix, a counter site wants nothing when
// profiling is off, and the window manager wants no graphics body. The
// dependency file is the claim: no track store, math3d, profiling, or
// graphics.h below.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY

#include <afterhours/src/low_level_state.h>
#include <afterhours/src/plugins/texture_manager.h>
#include <afterhours/src/plugins/ui/render_primitives.h>
#include <afterhours/src/plugins/window_manager.h>

#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>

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

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main() {
  // The clock the texture manager actually reads.
  motion::set_time_scale(2.f);
  CHECK(near(motion::scaled_dt(0.25f), 0.5f));
  motion::pause(true);
  CHECK(motion::is_paused() && near(motion::scaled_dt(0.25f), 0.f));
  motion::pause(false);
  motion::set_time_scale(-1.f);
  CHECK(near(motion::time_scale(), 0.f));
  motion::set_time_scale(1.f);
  CHECK(texture_manager::idx_to_sprite_frame(2, 3).x > 0.f);

  // Identity, and the stacks that start from it.
  const MatrixType identity = matrix_identity();
  CHECK(identity.m0 == 1.f && identity.m5 == 1.f && identity.m10 == 1.f &&
        identity.m15 == 1.f);
  CHECK(identity.m1 == 0.f && identity.m12 == 0.f);
  MatrixType shifted = identity;
  shifted.m12 = 7.f;
  CHECK(matrix_multiply(shifted, identity).m12 == 7.f);
  CHECK(matrix_multiply(identity, shifted).m12 == 7.f);
  detail_lowlevel::State state;
  CHECK(state.modelview[0].m0 == 1.f && state.projection[0].m5 == 1.f &&
        state.texture[0].m10 == 1.f);

  // A disabled counter does not even evaluate its value.
  int evaluated = 0;
  AFTERHOURS_PROFILE_COUNTER(collector, "render.draws", "count", ++evaluated);
  CHECK(evaluated == 0);
  Arena arena;
  ui::RenderCommandBuffer buffer(arena);
  CHECK(buffer.empty());

  // Resolution spelling is what the stringstream used to write, stream
  // operator included.
  const window_manager::Resolution rez{1920, 1080};
  CHECK(std::string(rez) == "(1920,1080)");
  std::ostringstream out;
  out << rez;
  CHECK(out.str() == "(1920,1080)");
  CHECK(window_manager::fetch_current_resolution().width > 0);
  window_manager::set_window_size(1024, 576);
  CHECK(window_manager::fetch_current_resolution() ==
        window_manager::Resolution({1024, 576}));
  const auto viewport = window_manager::content_viewport(1024, 576);
  CHECK(near(viewport.dest.width, 1024.f));

  std::printf("small_hot_edges_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
