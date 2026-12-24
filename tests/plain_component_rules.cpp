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
