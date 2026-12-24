// lod_test.cpp
// Lod::update under the none backend: levels change at threshold * (1 +/-
// margin), not at the threshold, so a copy hovering on the line holds. The
// second half covers per-threshold margins and LodState's swaps; what a swap
// looks like in pixels is lod_chain_test's job.

#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/lod.h>

#include <cstdio>
#include <vector>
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

int main() {
  // cartographer's numbers: out at 35, back at 25.
  {
    Lod lod;
    const float m = 1.f / 6.f;
    check(lod.update(30.f, {30.f}, m) == 0, "on the threshold stays near");
    check(lod.update(34.f, {30.f}, m) == 0, "inside the margin stays near");
    check(lod.update(36.f, {30.f}, m) == 1, "past the margin goes far");
    check(lod.update(30.f, {30.f}, m) == 1, "back on the threshold stays far");
    check(lod.update(26.f, {30.f}, m) == 1, "inside the margin stays far");
    check(lod.update(24.f, {30.f}, m) == 0, "past the margin comes back");
  }

  // Jitter across the threshold every frame never switches.
  {
    Lod lod;
    int switches = 0, last = 0;
    for (int i = 0; i < 100; i++) {
      int level = lod.update(i % 2 ? 31.f : 29.f, {30.f});
      if (level != last) switches++;
      last = level;
    }
    check(switches == 0, "jitter on the line never switches");
  }

  // Several levels, and jumping straight to the far end.
  {
    Lod lod;
    check(lod.update(500.f, {10.f, 50.f, 100.f}) == 3, "far copy jumps to the last level");
    check(lod.update(70.f, {10.f, 50.f, 100.f}) == 2, "steps in one band");
    check(lod.update(1.f, {10.f, 50.f, 100.f}) == 0, "close copy jumps to level 0");
  }

  // Thresholds shrinking under an existing level clamp instead of indexing
  // past the end.
  {
    Lod lod;
    lod.update(500.f, {10.f, 50.f, 100.f});
    check(lod.update(500.f, {10.f}) == 1, "fewer thresholds clamp the level");
  }

  // update_sq agrees with update on squared input, margins included.
  {
    Lod a, b;
    const float dists[] = {30.f, 34.f, 36.f, 30.f, 26.f, 24.f, 500.f, 70.f, 1.f};
    bool same = true;
    for (float d : dists) {
      if (a.update(d, {10.f, 30.f, 100.f}, 1.f / 6.f) !=
          b.update_sq(d * d, {10.f, 30.f, 100.f}, 1.f / 6.f))
        same = false;
    }
    check(same, "update_sq matches update on squared distances");
    Lod c;
    check(c.update_sq(36.f * 36.f, {30.f}, 1.f / 6.f) == 1, "update_sq goes far past the margin");
    check(c.update_sq(26.f * 26.f, {30.f}, 1.f / 6.f) == 1, "update_sq holds inside the margin");
    check(c.update_sq(24.f * 24.f, {30.f}, 1.f / 6.f) == 0, "update_sq comes back past the margin");
  }

  // --- per-threshold margins ---

  // A wide margin where cards take over, a narrow one where copies vanish.
  // One shared margin could not express both, and the same distance past
  // each line must do different things.
  {
    std::vector<LodThreshold> rules{{10.f, 0.5f}, {100.f, 0.05f}};
    Lod lod;
    check(lod.update(14.f, rules) == 0, "wide margin holds 40% past its line");
    check(lod.update(16.f, rules) == 1, "wide margin lets go past 50%");
    check(lod.update(104.f, rules) == 1, "narrow margin holds 4% past");
    check(lod.update(106.f, rules) == 2, "narrow margin lets go past 5%");
    check(lod.update(96.f, rules) == 2, "narrow margin holds on the way back");
    check(lod.update(94.f, rules) == 1, "narrow margin returns inside 5%");
    check(lod.update(6.f, rules) == 1, "wide margin holds on the way back");
    check(lod.update(4.f, rules) == 0, "wide margin returns inside half");

    Lod a, b;
    bool same = true;
    for (float d : {14.f, 16.f, 104.f, 106.f, 96.f, 94.f, 6.f, 4.f, 500.f})
      if (a.update(d, rules) != b.update_sq(d * d, rules)) same = false;
    check(same, "per-threshold update_sq matches update");
  }

  // --- swaps ---

  {
    std::vector<LodThreshold> rules{{10.f, 0.f, LodSwap::Dither, 0.25f},
                                    {100.f, 0.f, LodSwap::CrossFade, 0.5f}};

    // Spawning far away snaps: there is nothing to fade from.
    LodState spawned;
    LodBlend first = spawned.update(500.f, rules, 0.016f);
    check(first.level == 2 && !first.transitioning(),
          "first update snaps to the far level");

    LodState st;
    st.update(1.f, rules, 0.016f);
    LodBlend crossing = st.update(20.f, rules, 0.f);
    check(crossing.level == 1 && crossing.from == 0 &&
              crossing.swap == LodSwap::Dither && crossing.t == 0.f,
          "crossing starts the threshold's own swap at zero");
    LodBlend half = st.update(20.f, rules, 0.125f);
    check(half.transitioning() && half.t > 0.49f && half.t < 0.51f,
          "half the fade time is half the swap");
    check(st.update(20.f, rules, 0.01f).t > half.t,
          "the swap keeps its elapsed time across frames");
    LodBlend done = st.update(20.f, rules, 1.f);
    check(done.level == 1 && !done.transitioning() && done.t == 1.f,
          "the swap finishes and stays finished");

    // Each boundary brings its own kind and duration, in both directions.
    LodBlend out = st.update(200.f, rules, 0.f);
    check(out.swap == LodSwap::CrossFade && out.from == 1 && out.level == 2,
          "the outer boundary cross-fades");
    st.update(200.f, rules, 1.f);
    LodBlend back = st.update(50.f, rules, 0.25f);
    check(back.swap == LodSwap::CrossFade && back.from == 2 &&
              back.level == 1 && back.t > 0.49f && back.t < 0.51f,
          "coming back over the outer boundary uses its rule and its 0.5s");

    // A teleport across both boundaries fades straight from old to new under
    // the first boundary crossed, rather than visiting the middle level.
    LodState jump;
    jump.update(1.f, rules, 0.016f);
    LodBlend teleported = jump.update(500.f, rules, 0.f);
    check(teleported.level == 2 && teleported.from == 0 &&
              teleported.swap == LodSwap::Dither,
          "a multi-level jump swaps old level for new");

    // Changing direction midway restarts from the level it was heading to.
    LodState fickle;
    fickle.update(1.f, rules, 0.016f);
    fickle.update(20.f, rules, 0.125f);
    LodBlend reversed = fickle.update(1.f, rules, 0.f);
    check(reversed.level == 0 && reversed.from == 1 && reversed.t == 0.f,
          "reversing mid-fade starts again from the target level");

    // Instant, a zero duration, and reduced motion all land in one frame.
    std::vector<LodThreshold> instant{{10.f, 0.f, LodSwap::Instant, 0.25f}};
    LodState a; a.update(1.f, instant, 0.f);
    check(!a.update(20.f, instant, 0.f).transitioning(), "instant swaps at once");
    std::vector<LodThreshold> zerofade{{10.f, 0.f, LodSwap::Dither, 0.f}};
    LodState b; b.update(1.f, zerofade, 0.f);
    check(!b.update(20.f, zerofade, 0.f).transitioning(),
          "a zero fade duration is instant");
    LodState c; c.update(1.f, rules, 0.f);
    check(!c.update(20.f, rules, 0.f, /*reduced_motion=*/true).transitioning(),
          "reduced motion swaps instantly");
    LodState d; d.update(1.f, rules, 0.f);
    d.update(20.f, rules, 0.1f);
    check(!d.update(20.f, rules, 0.f, /*reduced_motion=*/true).transitioning(),
          "turning reduced motion on ends a swap already running");

    // A chain that loses its thresholds, and a state asked through squared
    // distance, both settle instead of indexing past the end.
    LodState e;
    e.update(500.f, rules, 0.f);
    check(e.update(500.f, std::span<const LodThreshold>{}, 0.f).level == 0,
          "no thresholds means level zero");
    LodState f;
    f.update_sq(1.f, rules, 0.f);
    LodBlend sq = f.update_sq(400.f, rules, 0.f);
    check(sq.level == 1 && sq.from == 0, "update_sq runs the same swap");
  }

  std::printf("lod_test: %d/%d checks passed\n", checks - failures, checks);
  return failures > 0 ? 1 : 0;
}
