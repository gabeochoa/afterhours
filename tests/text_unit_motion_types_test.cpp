// Describing staggered text names no track. This TU includes only the
// types header, so its dependency file is the claim: no animation store,
// track, spring, timeline, plugin, reveal, or profiling header.

#define AFTER_HOURS_USE_NONE 1

#include <afterhours/src/plugins/ui/text_unit_motion_types.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;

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
  TextUnitMotion motion;
  CHECK(motion.unit == TextUnit::Char);
  CHECK(motion.order == StaggerOrder::Forward);
  CHECK(near(motion.duration, 0.35f));

  motion.unit = TextUnit::Word;
  motion.order = StaggerOrder::CenterOut;
  CHECK(near(stagger_delay(2, 5, 0.04f, motion.order), 0.f));
  CHECK(near(stagger_delay(0, 5, 0.04f, motion.order), 0.08f));
  CHECK(near(stagger_delay(4, 5, 0.04f, StaggerOrder::Reverse), 0.f));
  CHECK(near(stagger_delay(0, 0, 0.04f, StaggerOrder::Forward), 0.f));
  // The random order is a seeded permutation, not a dice roll per call.
  CHECK(near(stagger_delay(3, 16, 0.04f, StaggerOrder::Random, 7),
             stagger_delay(3, 16, 0.04f, StaggerOrder::Random, 7)));

  CHECK(unit_key(0, UnitProp::X) != unit_key(0, UnitProp::Opacity));
  CHECK(unit_key(1, UnitProp::X) == unit_key(0, UnitProp::X) + 4);

  HasTextUnitMotion state;
  state.cfg = motion;
  state.spans = state.cache.get("one two three", state.cfg.unit);
  CHECK(state.spans.size() == 3);
  CHECK(!state.primed);

  const UnitDraw settled;
  CHECK(near(settled.opacity, 1.f) && near(settled.scale, 1.f));

  std::printf("text_unit_motion_types_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
