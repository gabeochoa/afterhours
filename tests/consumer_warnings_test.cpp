// Inline header helpers must be one object/function across both units.
#include <afterhours/src/plugins/animation/track.h>
#include <afterhours/src/plugins/color.h>
#include <afterhours/src/plugins/texture_manager.h>

#include <cstdio>

const void *consumer_warnings_other_red();
const void *consumer_warnings_other_darken();

int main() {
  // Instantiating on_step is what used to shadow Track::step.
  afterhours::motion::Track<float> track;
  track.on_step(0.5f, [](int) {});
  const bool ok =
      &afterhours::colors::red == consumer_warnings_other_red() &&
      reinterpret_cast<const void *>(&afterhours::colors::darken) ==
          consumer_warnings_other_darken();
  std::printf("consumer_warnings_test %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
