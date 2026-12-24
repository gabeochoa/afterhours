// common_components_test.cpp
// The logic in src/plugins/common_components.h, with the emphasis on where
// kart's versions went wrong: a full palette handing out a colour somebody
// already owned, and rotating in a full lobby doing the same. Wrap edges get
// tested exactly on the boundary, since "partly off-screen" is the whole
// reason padding exists.
//
// Build (from tests/):  make common_components_test

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/common_components.h>

#include <cstdio>
#include <set>
#include <tuple>
#include <vector>

using namespace afterhours;

static int tests_run = 0, tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

// Color has no operator== on the none backend.
static bool same(const Color &a, const Color &b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
static bool same(const std::optional<Color> &a, const Color &b) {
  return a.has_value() && same(*a, b);
}

static ManagesAvailableColors four() {
  return ManagesAvailableColors(std::vector<Color>{
      {10, 0, 0, 255}, {20, 0, 0, 255}, {30, 0, 0, 255}, {40, 0, 0, 255}});
}

void test_colors_are_unique_until_the_palette_runs_out() {
  auto colors = four();
  CHECK(colors.available_count() == 4 && colors.any_available());
  std::set<std::tuple<int, int, int>> handed_out;
  for (std::size_t owner = 0; owner < 4; owner++) {
    const auto c = colors.claim(owner);
    CHECK(c.has_value());
    handed_out.emplace(c->r, c->g, c->b);
  }
  CHECK(handed_out.size() == 4);
  CHECK(colors.available_count() == 0 && !colors.any_available());
  // Kart returned colors[0] here and recorded a second owner for it.
  CHECK(!colors.claim(99).has_value());
  CHECK(!colors.peek_next().has_value());
  CHECK(!colors.color_for(99).has_value());
  // And the four owners still hold what they had.
  CHECK(same(colors.color_for(0), Color{10, 0, 0, 255}));
}

void test_claiming_twice_and_releasing() {
  auto colors = four();
  CHECK(same(colors.claim(7), Color{10, 0, 0, 255}));
  CHECK(same(colors.claim(7), Color{10, 0, 0, 255})); // not a second colour
  CHECK(colors.available_count() == 3);
  CHECK(same(colors.claim(8), Color{20, 0, 0, 255}));

  CHECK(colors.release(7));
  CHECK(!colors.release(7)); // already gone
  CHECK(colors.available_count() == 3);
  // The freed colour is the next one out, and 8 keeps its own.
  CHECK(same(colors.claim(9), Color{10, 0, 0, 255}));
  CHECK(same(colors.color_for(8), Color{20, 0, 0, 255}));

  colors.release_all();
  CHECK(colors.available_count() == 4 && !colors.color_for(8).has_value());
}

void test_claim_from_a_start_wraps_around_the_palette() {
  auto colors = four();
  CHECK(same(colors.claim(0, 2), Color{30, 0, 0, 255}));
  CHECK(same(colors.claim(1, 2), Color{40, 0, 0, 255}));
  CHECK(same(colors.claim(2, 2), Color{10, 0, 0, 255})); // wrapped
  // A slot number past the end is fine.
  CHECK(same(colors.peek_next(17), Color{20, 0, 0, 255}));
  CHECK(colors.available_count() == 1); // peeking takes nothing
}

void test_rotating_colours() {
  auto colors = four();
  colors.claim(0); // 10
  colors.claim(1); // 20
  // Skips the taken colour and never comes back with the same one.
  CHECK(same(colors.claim_next(0), Color{30, 0, 0, 255}));
  CHECK(colors.available_count() == 2); // 10 freed, 30 taken
  CHECK(same(colors.claim_next(0), Color{40, 0, 0, 255}));
  CHECK(same(colors.claim_next(0), Color{10, 0, 0, 255})); // wrapped past 20
  // Rotating with nothing claimed just claims.
  CHECK(same(colors.claim_next(5), Color{30, 0, 0, 255}));

  // A full lobby: everybody keeps their own colour. Kart handed the
  // rotating player colors[0], which someone else was wearing.
  colors.claim(6);
  CHECK(!colors.any_available());
  for (std::size_t owner : {0u, 1u, 5u, 6u}) {
    const auto before = colors.color_for(owner);
    CHECK(same(colors.claim_next(owner), *before));
  }
  std::set<int> worn;
  for (std::size_t owner : {0u, 1u, 5u, 6u})
    worn.insert(colors.color_for(owner)->r);
  CHECK(worn.size() == 4);
  CHECK(!colors.claim_next(99).has_value()); // full, and no colour to keep
}

void test_default_palette_and_empty_one() {
  ManagesAvailableColors colors;
  CHECK(colors.palette().size() == 8);
  CHECK(same(colors.palette()[0], Color{0, 121, 241, 255}));
  std::set<std::tuple<int, int, int>> distinct;
  for (const Color &c : colors.palette())
    distinct.emplace(c.r, c.g, c.b);
  CHECK(distinct.size() == 8);

  ManagesAvailableColors empty(std::vector<Color>{});
  CHECK(!empty.claim(0).has_value() && !empty.any_available());
  CHECK(!empty.claim_next(0).has_value() && !empty.release(0));
}

void test_wrap_edges() {
  const RectangleType screen{0, 0, 1280, 720};
  const CanWrapAround wrap(50.f);

  // Inside, and exactly on each padded edge, nothing moves.
  for (Vector2Type p : {Vector2Type{640, 360}, Vector2Type{0, 0},
                        Vector2Type{1280, 720}, Vector2Type{1330, 360},
                        Vector2Type{-50, 360}, Vector2Type{640, 770},
                        Vector2Type{640, -50}}) {
    const Vector2Type out = wrap.wrap(p, screen);
    CHECK(out.x == p.x && out.y == p.y);
    CHECK(!wrap.is_outside(p, screen));
  }
  // A hair past, and it lands a padding beyond the opposite edge.
  CHECK(wrap.wrap({1330.5f, 360}, screen).x == -50.f);
  CHECK(wrap.wrap({-50.5f, 360}, screen).x == 1330.f);
  CHECK(wrap.wrap({640, 770.5f}, screen).y == -50.f);
  CHECK(wrap.wrap({640, -50.5f}, screen).y == 770.f);
  CHECK(wrap.is_outside({1330.5f, 360}, screen));
  // The other axis is left alone.
  const Vector2Type corner = wrap.wrap({2000, -500}, screen);
  CHECK(corner.x == -50.f && corner.y == 770.f);
  CHECK(wrap.wrap({2000, 123}, screen).y == 123.f);
  // Ten screens away wraps once, not modulo.
  CHECK(wrap.wrap({12800, 360}, screen).x == -50.f);
}

void test_wrap_bounds_that_are_not_the_screen() {
  // A camera viewport in world coordinates, which is kart's real case.
  const RectangleType world{1000, -400, 640, 360};
  const CanWrapAround wrap(20.f);
  CHECK(wrap.wrap({1661, -200}, world).x == 980.f); // 1000 - 20
  CHECK(wrap.wrap({979, -200}, world).x == 1660.f);
  CHECK(wrap.wrap({1200, -19}, world).y == -420.f);
  CHECK(wrap.wrap({1200, -421}, world).y == -20.f);
  const Vector2Type inside = wrap.wrap({1000, -400}, world);
  CHECK(inside.x == 1000 && inside.y == -400);

  // No padding, negative padding, and a rectangle with no area.
  CHECK(CanWrapAround(0).wrap({1281, 0}, {0, 0, 1280, 720}).x == 0.f);
  CHECK(CanWrapAround(-10).wrap({1281, 0}, {0, 0, 1280, 720}).x == 0.f);
  const Vector2Type untouched = wrap.wrap({99, 99}, {0, 0, 0, 0});
  CHECK(untouched.x == 99 && untouched.y == 99);
  // One axis can have area while the other doesn't.
  const Vector2Type flat = wrap.wrap({2000, 99}, {0, 0, 1280, 0});
  CHECK(flat.x == -20.f && flat.y == 99.f);
  CHECK(CanWrapAround{}.padding == 50.f);
}

void test_teams() {
  const TeamID a(0), also_a(0), b(1), none, also_none(-1);
  CHECK(a.has_team() && !none.has_team() && none.team_id == -1);
  CHECK(a.same_team(also_a) && !a.same_team(b));
  CHECK(a.opposing(b) && b.opposing(a) && !a.opposing(also_a));
  // The case a bare == gets wrong.
  CHECK(!none.same_team(also_none));
  CHECK(!none.opposing(a) && !a.opposing(none));
}

void test_components_attach_to_entities() {
  Entity &lobby = EntityHelper::createEntity();
  auto &colors = lobby.addComponent<ManagesAvailableColors>();
  Entity &car = EntityHelper::createEntity();
  car.addComponent<CanWrapAround>(25.f);
  car.addComponent<TeamID>(1);
  EntityHelper::merge_entity_arrays();

  CHECK(colors.claim(car.id).has_value());
  CHECK(car.get<CanWrapAround>().padding == 25.f);
  CHECK(car.get<TeamID>().team_id == 1);
  int wrapped = 0;
  EntityQuery()
      .whereHasComponent<CanWrapAround>()
      .for_each([&](Entity &) { wrapped++; });
  CHECK(wrapped == 1);
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
}

int main() {
  printf("=== Common component tests ===\n\n");
  struct T {
    const char *n;
    void (*f)();
  };
  T tests[] = {
      {"colors_are_unique_until_the_palette_runs_out",
       test_colors_are_unique_until_the_palette_runs_out},
      {"claiming_twice_and_releasing", test_claiming_twice_and_releasing},
      {"claim_from_a_start_wraps_around_the_palette",
       test_claim_from_a_start_wraps_around_the_palette},
      {"rotating_colours", test_rotating_colours},
      {"default_palette_and_empty_one", test_default_palette_and_empty_one},
      {"wrap_edges", test_wrap_edges},
      {"wrap_bounds_that_are_not_the_screen",
       test_wrap_bounds_that_are_not_the_screen},
      {"teams", test_teams},
      {"components_attach_to_entities", test_components_attach_to_entities},
  };
  for (auto &t : tests) {
    printf("  Running: %s\n", t.n);
    t.f();
  }
  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  if (tests_passed != tests_run) {
    printf("FAILURES: %d\n", tests_run - tests_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
