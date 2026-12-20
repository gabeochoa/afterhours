#include <afterhours/src/plugins/interaction.h>

#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using namespace afterhours::interaction;

static int checks_run = 0, checks_passed = 0;
static void check(bool c, const std::string &w) {
  checks_run++;
  if (c) checks_passed++; else fprintf(stderr, "  FAIL: %s\n", w.c_str());
}

using C = Candidate<std::string>;

int main() {
  check(!choose<std::string>({}).has_value(), "no candidates, no pick");

  {
    // The rope case: a closer untied flag must not shadow a tied pole
    // the player can actually act on.
    std::vector<C> candidates = {
        {"untied flag", 0.4f, 2.f, 0, 7},
        {"tied pole", 1.8f, 2.f, 1, 3},
    };
    auto picked = choose<std::string>(candidates);
    check(picked && picked->target == "tied pole",
          "priority beats distance");
    candidates[1].distance = 2.5f;
    picked = choose<std::string>(candidates);
    check(picked && picked->target == "untied flag",
          "priority doesn't reach outside its own radius");
  }

  {
    std::vector<C> candidates = {
        {"far", 1.5f, 2.f, 0, 1},
        {"near", 0.5f, 2.f, 0, 9},
        {"disabled nearest", 0.1f, 2.f, 5, 2, false},
    };
    check(choose<std::string>(candidates)->target == "near",
          "nearest wins within a priority, disabled never does");
  }

  {
    std::vector<C> candidates = {
        {"b", 1.f, 2.f, 0, 20},
        {"a", 1.f, 2.f, 0, 10},
        {"c", 1.f, 2.f, 0, 30},
    };
    check(choose<std::string>(candidates)->target == "a",
          "exact tie goes to the lower tiebreak");
    std::vector<C> shuffled = {candidates[2], candidates[0], candidates[1]};
    check(choose<std::string>(shuffled)->target == "a",
          "scan order doesn't change a tied pick");
    for (auto &c : candidates) c.tiebreak = 0;
    check(choose<std::string>(candidates)->target == "b",
          "full tie keeps the first candidate");
  }

  {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<C> candidates = {
        {"outside", 2.01f, 2.f, 9, 1},
        {"nan distance", nan, 2.f, 9, 2},
        {"nan radius", 0.f, nan, 9, 3},
        {"negative", -1.f, 2.f, 9, 4},
    };
    check(!choose<std::string>(candidates).has_value(),
          "out of radius, NaN, and negative all pick nothing");
    candidates.push_back({"on the edge", 2.f, 2.f, 0, 5});
    check(choose<std::string>(candidates)->target == "on the edge",
          "radius is inclusive");
  }

  {
    // Targets don't have to be entities: a station index works too.
    std::vector<Candidate<int>> stations = {{1, 0.9f, 1.f}, {0, 0.2f, 1.f}};
    check(choose<int>(stations)->target == 0, "non-entity targets");
  }

  printf("interaction_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
