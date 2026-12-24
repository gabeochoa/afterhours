// A consumer who puts the library on -I instead of -isystem hears every
// warning inside it. This target compiles that way, with -Wshadow and
// -Wunused-function as errors, over two translation units: a static helper
// in a public header warns in the unit that does not use it, and an inline
// one also has to be the same function in both.
#include <afterhours/src/plugins/animation/track.h>
#include <afterhours/src/plugins/color.h>
#include <afterhours/src/plugins/texture_manager.h>

#include <cstdio>

const void *consumer_warnings_other_red();
const void *consumer_warnings_other_darken();

int main() {
  int failures = 0;
  auto check = [&](bool ok, const char *what) {
    if (!ok) {
      ++failures;
      std::fprintf(stderr, "FAIL: %s\n", what);
    }
  };

  // Instantiating on_step is what used to shadow Track::step.
  afterhours::motion::Track<float> track;
  int steps = 0;
  track.on_step(0.5f, [&](int) { ++steps; });
  check(steps == 0, "on_step registers without firing");

  check(&afterhours::colors::red == consumer_warnings_other_red(),
        "a header colour is one object program-wide");
  check(reinterpret_cast<const void *>(&afterhours::colors::darken) ==
            consumer_warnings_other_darken(),
        "a header helper is one function program-wide");
  check(afterhours::colors::darken(afterhours::colors::red, 0.5f).r <
            afterhours::colors::red.r,
        "and it still darkens");

  if (!failures)
    std::printf("consumer_warnings_test PASS\n");
  return failures ? 1 : 0;
}
