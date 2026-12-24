// No afterhours include, and the Makefile gives this file no include path
// that could find one. If the rules ever grow a dependency on the library,
// this stops compiling instead of letting the test pass on a technicality.
#include "plain_component_rules.h"

namespace rules {

int score(const Run &run) { return run.stones * 10 - run.throws; }

int score_after_a_second() {
  Run run;
  Hand hand{0.f, 0.f, 3};
  for (int i = 0; i < 4; ++i)
    advance(run, hand, 0.25f);
  return score(run); // one stone thrown: 10 - 1
}

} // namespace rules
