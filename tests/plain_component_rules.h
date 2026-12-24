#pragma once
// A stand-in for a game's rules header. The Makefile compiles
// plain_component_rules.cpp with no afterhours include path at all, which is
// the point of the test: this file must not need the library, and the build
// would fail rather than quietly pass if someone included it here.

namespace rules {

struct Run {
  int stones = 0;
  int throws = 0;
  float elapsed = 0.f;
  bool finished = false;
};

struct Hand {
  float x = 0.f;
  float y = 0.f;
  int held = 0;
};

inline void advance(Run &run, Hand &hand, float dt) {
  if (run.finished)
    return;
  run.elapsed += dt;
  hand.x += dt * 2.f;
  if (hand.held > 0 && run.elapsed >= 1.f) {
    hand.held -= 1;
    run.stones += 1;
    run.throws += 1;
  }
}

// Defined in the translation unit that cannot see afterhours, so the ECS
// test linking against it proves both sides agree on the same struct.
int score_after_a_second();
int score(const Run &run);

} // namespace rules
