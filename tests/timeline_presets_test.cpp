// tetr's shape: a game with no UI shakes its camera. This file includes the
// preset header and no other afterhours header, and the Makefile rule reads
// the dependency file afterwards, so "UI-free" is checked rather than
// asserted in a comment.
#include <afterhours/src/plugins/animation/presets.h>

#include <cmath>
#include <cstdio>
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

static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

int main() {
  const auto sh = presets::shake(0.28f);
  check(sh.keys.size() == 5, "shake keeps its five keyframes");
  check(near(sh.keys[0].t, 0.f) && near(sh.keys[0].v, 0.f) &&
            near(sh.keys[1].t, 0.079996f) && near(sh.keys[1].v, 1.f) &&
            near(sh.keys[2].t, 0.159992f) && near(sh.keys[2].v, -1.f) &&
            near(sh.keys[3].t, 0.219996f) && near(sh.keys[3].v, 0.667f) &&
            near(sh.keys[4].t, 0.28f) && near(sh.keys[4].v, 0.f),
        "the keyframes moved byte for byte");
  check(sh.repeat == motion::Timeline::Repeat::Once &&
            sh.curve == motion::curves::ease_out_quad,
        "shake runs once on ease_out_quad");
  // Halfway through the first segment the curve has covered three quarters
  // of it, which is what makes the hit feel like a hit.
  check(near(sh.at(0.039998f), 0.75f), "shake is at 0.75 halfway to the peak");
  check(near(sh.at(0.f), 0.f) && near(sh.at(0.28f), 0.f) &&
            near(sh.at(10.f), 0.f),
        "shake starts, ends and stays at rest");
  check(!sh.finished(0.27f) && sh.finished(0.28f), "shake finishes on time");

  // The camera tetr hand-wrote this for: eight pixels of offset, both ways,
  // back to exactly nothing so the view doesn't drift.
  const float amplitude = 8.f;
  check(near(sh.at(0.079996f) * amplitude, 8.f) &&
            near(sh.at(0.159992f) * amplitude, -8.f) &&
            near(sh.at(0.28f) * amplitude, 0.f),
        "a camera offset reaches +8, -8 and returns to 0");
  const auto slow = presets::shake(1.f);
  check(near(slow.length(), 1.f) && near(slow.keys[1].t, 0.2857f),
        "a longer shake stretches the same shape");
  check(near(presets::shake().length(), 0.28f), "the default shake is 0.28s");

  const auto sp = presets::spin(0.9f);
  check(sp.repeat == motion::Timeline::Repeat::Loop && sp.curve == nullptr,
        "spin loops linearly");
  check(near(sp.at(0.45f), 0.5f) && near(sp.at(0.9f), 0.f) &&
            near(sp.at(1.35f), 0.5f),
        "spin wraps at its length instead of stopping");
  check(near(sp.at(-0.225f), 0.75f), "spin before zero wraps the other way");
  check(!sp.finished(1000.f), "spin never finishes");

  const auto pu = presets::pulse(0.5f);
  check(pu.repeat == motion::Timeline::Repeat::PingPong &&
            pu.curve == motion::curves::ease_in_out_quad,
        "pulse ping-pongs on ease_in_out_quad");
  check(near(pu.at(0.125f), 0.125f) && near(pu.at(0.25f), 0.5f) &&
            near(pu.at(0.5f), 1.f),
        "pulse eases out of rest and into the peak");
  check(near(pu.at(0.75f), 0.5f) && near(pu.at(1.f), 0.f) &&
            near(pu.at(1.5f), 1.f),
        "pulse comes back down and goes up again");
  check(!pu.finished(1000.f), "pulse never finishes");
  check(near(presets::spin().length(), 0.9f) &&
            near(presets::pulse().length(), 0.5f),
        "the defaults didn't move with the file");

  std::printf("timeline_presets: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
