// random_engine_test.cpp
// Coverage for the seedable RandomEngine (src/random_engine.h) and the
// ECS-integrated random path (EntityQuery::gen_random). The whole point of a
// seedable RNG is reproducibility: same seed -> same sequence. This locks that
// contract, plus the range/index bounds and the string-seed hashing.
//
// Build (from tests/, via the Makefile):  make random_engine_test
// Standalone (note the -DAFTER_HOURS_ENABLE_RANDOM build flag — random.h's own
// ODR guidance prefers the flag over an in-source define):
//   clang++ -std=c++20 -DAFTER_HOURS_ENABLE_RANDOM \
//     -isystem <root-with-afterhours-symlink> -isystem vendor \
//     random_engine_test.cpp -o /tmp/t && /tmp/t

#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_ENTITY_QUERY
#define AFTER_HOURS_SYSTEM
#include <afterhours/ah.h>
#include <afterhours/src/plugins/random.h>
#include <afterhours/src/random_engine.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace afterhours;

static int tests_run = 0, tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond) tests_passed++;
  else fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

// Same seed -> identical sequence (the core reproducibility contract).
void test_same_seed_same_sequence() {
  auto &r = RandomEngine::get();
  r.set_seed(std::uint32_t{12345});
  std::vector<int> a;
  for (int i = 0; i < 16; i++) a.push_back(r.get_int(0, 1000000));
  r.set_seed(std::uint32_t{12345});
  std::vector<int> b;
  for (int i = 0; i < 16; i++) b.push_back(r.get_int(0, 1000000));
  CHECK(a == b);
}

// Different seeds -> (almost certainly) different sequences.
void test_different_seed_differs() {
  auto &r = RandomEngine::get();
  r.set_seed(std::uint32_t{1});
  std::vector<int> a;
  for (int i = 0; i < 16; i++) a.push_back(r.get_int(0, 1000000));
  r.set_seed(std::uint32_t{2});
  std::vector<int> b;
  for (int i = 0; i < 16; i++) b.push_back(r.get_int(0, 1000000));
  CHECK(a != b);
}

void test_string_seed_stable() {
  auto &r = RandomEngine::get();
  r.set_seed(std::string{"level-3"});
  int x = r.get_int(0, 1000000);
  r.set_seed(std::string{"level-3"});
  int y = r.get_int(0, 1000000);
  CHECK(x == y);
  CHECK(r.get_seed() == 2911412057u);
  CHECK(x == 288888);
}

void test_golden_vectors() {
  RNGStream raw(std::uint32_t{12345});
  const std::uint32_t expected_raw[] = {
      3992670690u, 3823185381u, 1358822685u, 561383553u,
      789925284u,  170765737u,  878579710u,  3549516158u};
  for (auto want : expected_raw) CHECK(raw.next_u32() == want);

  RNGStream raw42(std::uint32_t{42});
  CHECK(raw42.next_u32() == 1608637542u);
  CHECK(raw42.next_u32() == 3421126067u);
  CHECK(raw42.next_u32() == 4083286876u);
  CHECK(raw42.next_u32() == 787846414u);

  RNGStream ints(std::uint32_t{12345});
  const int expected_ints[] = {929617, 890155, 316375, 130707,
                               183918, 39759,  204560, 826436};
  for (int want : expected_ints) CHECK(ints.get_int(0, 1000000) == want);

  RNGStream floats(std::uint32_t{12345});
  const std::uint32_t expected_float_bits[] = {0x3f5bf6a2u, 0x3f47c25au,
                                               0xbebc080cu, 0xbf3d13f0u};
  for (auto want : expected_float_bits) {
    float got = floats.get_float(-1.0f, 1.0f);
    std::uint32_t got_bits = 0;
    memcpy(&got_bits, &got, sizeof(got_bits));
    CHECK(got_bits == want);
    CHECK(got >= -1.0f && got < 1.0f);
  }

  RNGStream bools(std::uint32_t{12345});
  const int expected_bools[] = {1, 1, 0, 0, 0, 0, 0, 1};
  for (int want : expected_bools) CHECK((bools.get_bool() ? 1 : 0) == want);

  RNGStream named(std::string{"level-3"});
  CHECK(named.get_seed() == 2911412057u);
  CHECK(named.get_int(0, 1000000) == 288888);

  RNGStream degenerate(std::uint32_t{7});
  CHECK(degenerate.get_int(42, 42) == 42);
  RNGStream full(std::uint32_t{7});
  CHECK(full.get_int(INT32_MIN, INT32_MAX) == -1819742033);
  CHECK(full.get_int(INT32_MIN, INT32_MAX) == -1171069756);
  RNGStream flat(std::uint32_t{7});
  CHECK(flat.get_float(3.0f, 3.0f) == 3.0f);
}

// get_int is inclusive [a,b] and stays in range.
void test_int_range_bounds() {
  auto &r = RandomEngine::get();
  r.set_seed(std::uint32_t{7});
  bool in_range = true;
  for (int i = 0; i < 1000; i++) {
    int v = r.get_int(5, 10);
    if (v < 5 || v > 10) { in_range = false; break; }
  }
  CHECK(in_range);
  // degenerate range [k,k] always yields k
  CHECK(r.get_int(42, 42) == 42);
}

// get_float stays within [a,b).
void test_float_range_bounds() {
  auto &r = RandomEngine::get();
  r.set_seed(std::uint32_t{9});
  bool in_range = true;
  for (int i = 0; i < 1000; i++) {
    float v = r.get_float(-1.0f, 1.0f);
    if (v < -1.0f || v > 1.0f) { in_range = false; break; }
  }
  CHECK(in_range);
}

// get_index: valid index for non-empty, -1 for empty.
void test_get_index() {
  auto &r = RandomEngine::get();
  r.set_seed(std::uint32_t{3});
  std::vector<int> empty;
  CHECK(r.get_index(empty) == -1);
  std::vector<int> five(5, 0);
  bool valid = true;
  for (int i = 0; i < 1000; i++) {
    int idx = r.get_index(five);
    if (idx < 0 || idx >= 5) { valid = false; break; }
  }
  CHECK(valid);
}

// ECS-integrated gen_random: seeded -> reproducible entity pick; empty -> none.
void test_gen_random_reproducible() {
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
  struct Mark : BaseComponent {};
  for (int i = 0; i < 10; i++)
    EntityHelper::createEntity().addComponent<Mark>();
  EntityHelper::merge_entity_arrays();

  RandomEngine::get().set_seed(std::uint32_t{555});
  auto first = EntityQuery().whereHasComponent<Mark>().gen_random();
  RandomEngine::get().set_seed(std::uint32_t{555});
  auto second = EntityQuery().whereHasComponent<Mark>().gen_random();
  CHECK(first.has_value() && second.has_value());
  CHECK(first.has_value() && second.has_value() &&
        first->id == second->id); // same seed -> same pick

  // empty query -> no value
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
  struct Absent : BaseComponent {};
  auto none = EntityQuery().whereHasComponent<Absent>().gen_random();
  CHECK(!none.has_value());
}

void test_stream_save_restores_mid_sequence() {
  RNGStream live(std::uint32_t{2024});
  for (int i = 0; i < 37; i++) (void)live.get_int(0, 1000);
  const std::string saved = live.save();
  std::vector<int> expected;
  for (int i = 0; i < 20; i++) expected.push_back(live.get_int(0, 1000000));

  auto restored = RNGStream::load(saved);
  CHECK(restored.has_value());
  if (!restored) return;
  CHECK(restored->get_seed() == 2024u);
  std::vector<int> got;
  for (int i = 0; i < 20; i++) got.push_back(restored->get_int(0, 1000000));
  CHECK(got == expected);
  CHECK(!RNGStream::load("not a stream").has_value());
}

void test_streams_are_independent() {
  RNGStream shop(std::uint32_t{7}), battle(std::uint32_t{7});
  RNGStream battle_alone(std::uint32_t{7});
  for (int i = 0; i < 50; i++) (void)shop.get_int(0, 100);
  bool same = true;
  for (int i = 0; i < 20; i++)
    same = same && battle.get_int(0, 1000) == battle_alone.get_int(0, 1000);
  CHECK(same);
}

void test_gen_random_takes_a_stream() {
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
  struct Pick : BaseComponent {};
  for (int i = 0; i < 10; i++)
    EntityHelper::createEntity().addComponent<Pick>();
  EntityHelper::merge_entity_arrays();
  RNGStream a(std::uint32_t{99}), b(std::uint32_t{99});
  auto first = EntityQuery().whereHasComponent<Pick>().gen_random(a);
  auto second = EntityQuery().whereHasComponent<Pick>().gen_random(b);
  CHECK(first.has_value() && second.has_value() && first->id == second->id);
  EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL();
}

void test_weighted_pick() {
  struct Event { int type; int weight; };
  const std::vector<Event> events = {{0, 10}, {1, 10}, {2, 3}, {3, 0}, {4, -5}};
  auto weight = [](const Event &e) { return e.weight; };

  RNGStream rng(std::uint32_t{20261219});
  std::vector<int> counts(5, 0);
  for (int i = 0; i < 23000; i++) {
    auto picked = random::weighted_pick(rng, std::span<const Event>(events), weight);
    if (!picked) { CHECK(picked.has_value()); return; }
    counts[static_cast<std::size_t>(picked->type)]++;
  }
  // Seeded, so this is a fixed draw: 10/10/3 of 23000, well inside 5%.
  CHECK(counts[0] > 9500 && counts[0] < 10500);
  CHECK(counts[1] > 9500 && counts[1] < 10500);
  CHECK(counts[2] > 2700 && counts[2] < 3300);
  CHECK(counts[3] == 0 && counts[4] == 0);

  // The director shape: yesterday's and today's types leave the set and
  // the total, so a gated table draws like the table without them.
  const std::vector<int> fired = {0, 2};
  auto eligible = [&](const Event &e) {
    return std::find(fired.begin(), fired.end(), e.type) == fired.end();
  };
  RNGStream gated(std::uint32_t{7}), plain(std::uint32_t{7});
  const std::vector<Event> only = {{1, 10}};
  bool same = true;
  for (int i = 0; i < 50; i++) {
    auto a = random::weighted_pick(gated, std::span<const Event>(events), weight, eligible);
    auto b = random::weighted_pick(plain, std::span<const Event>(only), weight);
    same = same && a && b && a->type == 1 && b->type == 1;
  }
  CHECK(same);
  CHECK(gated.get_int(0, 1000000) == plain.get_int(0, 1000000));

  RNGStream empty_rng(std::uint32_t{1});
  const std::vector<Event> zeroes = {{0, 0}, {1, 0}};
  CHECK(!random::weighted_pick(empty_rng, std::span<const Event>(zeroes), weight));
  CHECK(!random::weighted_pick(empty_rng, std::span<const Event>(events), weight,
                               [](const Event &) { return false; }));
  // A refused pick consumes no roll.
  RNGStream fresh(std::uint32_t{1});
  CHECK(empty_rng.get_int(0, 1000000) == fresh.get_int(0, 1000000));
}

void test_shuffle_bag() {
  RNGStream rng(std::uint32_t{4242});
  random::ShuffleBag<int> bag({0, 1, 2, 3, 4, 5, 6});
  int previous = -1;
  for (int cycle = 0; cycle < 30; cycle++) {
    std::vector<int> drawn;
    for (int i = 0; i < 7; i++) {
      auto value = bag.draw(rng);
      if (!value || *value == previous) {
        CHECK(value.has_value() && *value != previous);
        return;
      }
      previous = *value;
      drawn.push_back(*value);
    }
    std::sort(drawn.begin(), drawn.end());
    CHECK((drawn == std::vector<int>{0, 1, 2, 3, 4, 5, 6}));
    CHECK(bag.remaining() == 0);
  }

  // Same seed, same order; reset forgets the seam.
  RNGStream a(std::uint32_t{9}), b(std::uint32_t{9});
  random::ShuffleBag<int> first({0, 1, 2, 3}), second({0, 1, 2, 3});
  bool same = true;
  for (int i = 0; i < 20; i++) same = same && first.draw(a) == second.draw(b);
  CHECK(same);

  random::ShuffleBag<int> empty;
  CHECK(!empty.draw(rng).has_value());
  random::ShuffleBag<int> one({5});
  CHECK(one.draw(rng) == 5 && one.draw(rng) == 5);
  random::ShuffleBag<int> weighted({1, 1, 1, 2});
  std::vector<int> drawn;
  for (int i = 0; i < 4; i++) drawn.push_back(*weighted.draw(rng));
  std::sort(drawn.begin(), drawn.end());
  CHECK((drawn == std::vector<int>{1, 1, 1, 2}));
}

int main() {
  printf("=== RandomEngine tests ===\n\n");
  struct T { const char *n; void (*f)(); };
  T tests[] = {
    {"same_seed_same_sequence", test_same_seed_same_sequence},
    {"different_seed_differs", test_different_seed_differs},
    {"string_seed_stable", test_string_seed_stable},
    {"golden_vectors", test_golden_vectors},
    {"int_range_bounds", test_int_range_bounds},
    {"float_range_bounds", test_float_range_bounds},
    {"get_index", test_get_index},
    {"gen_random_reproducible", test_gen_random_reproducible},
    {"stream_save_restores_mid_sequence", test_stream_save_restores_mid_sequence},
    {"streams_are_independent", test_streams_are_independent},
    {"gen_random_takes_a_stream", test_gen_random_takes_a_stream},
    {"weighted_pick", test_weighted_pick},
    {"shuffle_bag", test_shuffle_bag},
  };
  for (auto &t : tests) { printf("  Running: %s\n", t.n); t.f(); }
  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  if (tests_passed != tests_run) { printf("FAILURES: %d\n", tests_run - tests_passed); return 1; }
  printf("All checks passed!\n");
  return 0;
}
