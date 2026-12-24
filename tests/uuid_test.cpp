// uuid_test.cpp
// The promises src/plugins/uuid.h makes that a caller can't see by reading a
// single id: v7 never goes backwards within a generator (same millisecond,
// counter exhaustion, and a clock that steps back), seeded mode reproduces,
// OS mode doesn't repeat, and parse refuses anything that isn't canonical.
// A test can't check that std::random_device is really the OS CSPRNG, so
// nothing here pretends to -- what it does check is that the default isn't
// the seeded sequence in disguise.
//
// Build (from tests/):  make uuid_test

#include <afterhours/src/plugins/uuid.h>

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <thread>
#include <unordered_set>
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

static bool strictly_increasing(const std::vector<UUID> &ids) {
  for (std::size_t i = 1; i < ids.size(); i++)
    if (!(ids[i - 1] < ids[i]))
      return false;
  return true;
}

void test_shape_of_both_versions() {
  uuid::Generator g(42, [] { return std::int64_t{1733000000000}; });
  const UUID v4 = g.generate_v4();
  const UUID v7 = g.generate_v7();
  CHECK(v4.version() == 4 && v4.is_rfc9562() && !v4.is_nil());
  CHECK(v7.version() == 7 && v7.is_rfc9562() && !v7.is_nil());
  CHECK(v4.to_string().size() == 36);
  CHECK(v4.to_string()[14] == '4');
  CHECK(v7.to_string()[14] == '7');
  // Variant nibble is 8, 9, a or b in both.
  CHECK(std::string("89ab").find(v4.to_string()[19]) != std::string::npos);
  CHECK(std::string("89ab").find(v7.to_string()[19]) != std::string::npos);
  CHECK(v7.timestamp_ms() == std::optional<std::int64_t>{1733000000000});
  CHECK(!v4.timestamp_ms().has_value());
  CHECK(UUID{}.is_nil() && !UUID{}.is_rfc9562());
}

void test_v7_same_millisecond_is_strictly_increasing() {
  // 20k ids in one frozen millisecond: the 12-bit counter only holds 4096,
  // so this also covers borrowing the next millisecond several times over
  // rather than wrapping into duplicates.
  uuid::Generator g(7, [] { return std::int64_t{1000000}; });
  std::vector<UUID> ids;
  for (int i = 0; i < 20000; i++)
    ids.push_back(g.generate_v7());
  CHECK(strictly_increasing(ids));
  CHECK(std::set<UUID>(ids.begin(), ids.end()).size() == ids.size());
  // Stamped ahead of the frozen clock, but only by the milliseconds it had
  // to borrow.
  const auto last = ids.back().timestamp_ms().value();
  CHECK(last > 1000000 && last <= 1000000 + 20000 / 4096 + 1);
  // String order agrees with byte order, which is the point for a text key.
  std::vector<std::string> text;
  for (const auto &id : ids)
    text.push_back(id.to_string());
  CHECK(std::is_sorted(text.begin(), text.end()));
  CHECK(std::adjacent_find(text.begin(), text.end()) == text.end());
}

void test_v7_clock_going_backwards() {
  std::int64_t now = 500000;
  uuid::Generator g(9, [&] { return now; });
  std::vector<UUID> ids;
  for (int i = 0; i < 10; i++)
    ids.push_back(g.generate_v7());
  now = 400000; // NTP steps the clock back 100 seconds
  for (int i = 0; i < 10; i++)
    ids.push_back(g.generate_v7());
  CHECK(strictly_increasing(ids));
  // Still stamped with the time it already handed out, not the new clock.
  CHECK(ids.back().timestamp_ms() == std::optional<std::int64_t>{500000});
  now = 499999; // creeping back up, still behind
  ids.push_back(g.generate_v7());
  CHECK(strictly_increasing(ids));
  now = 500001; // real time takes over again
  ids.push_back(g.generate_v7());
  CHECK(strictly_increasing(ids));
  CHECK(ids.back().timestamp_ms() == std::optional<std::int64_t>{500001});
}

void test_v7_clock_out_of_range() {
  // A dead CMOS battery, then a clock set past the 48-bit field.
  uuid::Generator early(1, [] { return std::int64_t{-86400000}; });
  CHECK(early.generate_v7().timestamp_ms() == std::optional<std::int64_t>{0});
  uuid::Generator late(1, [] { return (std::int64_t{1} << 60); });
  const UUID id = late.generate_v7();
  CHECK(id.timestamp_ms() ==
        std::optional<std::int64_t>{(std::int64_t{1} << 48) - 1});
  CHECK(id.version() == 7 && id.is_rfc9562());
}

void test_seeded_is_reproducible() {
  auto run = [](std::uint64_t seed) {
    uuid::Generator g(seed, [] { return std::int64_t{123456789}; });
    std::vector<std::string> out;
    for (int i = 0; i < 8; i++) {
      out.push_back(g.generate_v4().to_string());
      out.push_back(g.generate_v7().to_string());
    }
    return out;
  };
  CHECK(run(12345) == run(12345));
  CHECK(run(12345) != run(12346));

  // The process-wide generator: seeding resets the sequence, and init()
  // puts it back on OS entropy rather than continuing the seeded one.
  uuid::init_seeded(555);
  CHECK(uuid::deterministic());
  const std::string first = uuid::generate_v4().to_string();
  uuid::init_seeded(555);
  CHECK(uuid::generate_v4().to_string() == first);
  uuid::init();
  CHECK(!uuid::deterministic());
  CHECK(uuid::generate_v4().to_string() != first);
}

void test_os_entropy_does_not_repeat() {
  uuid::Generator g;
  std::unordered_set<UUID> seen;
  for (int i = 0; i < 5000; i++)
    seen.insert(g.generate_v4());
  CHECK(seen.size() == 5000);
  // Two unseeded generators don't share a sequence.
  uuid::Generator other;
  CHECK(g.generate_v4() != other.generate_v4());
  // Real-clock v7 is still monotonic here, and stamped near now.
  const std::int64_t before = uuid::Generator::system_now_ms();
  std::vector<UUID> ids;
  for (int i = 0; i < 2000; i++)
    ids.push_back(g.generate_v7());
  CHECK(strictly_increasing(ids));
  const auto stamped = ids.front().timestamp_ms().value();
  CHECK(stamped >= before && stamped <= uuid::Generator::system_now_ms());
}

void test_parse_round_trips_and_rejects_garbage() {
  uuid::Generator g(3, [] { return std::int64_t{42}; });
  for (int i = 0; i < 20; i++) {
    const UUID id = i % 2 ? g.generate_v4() : g.generate_v7();
    CHECK(UUID::parse(id.to_string()) == std::optional<UUID>{id});
  }
  // Uppercase hex is the same id; to_string normalises it back down.
  const auto upper = UUID::parse("018F2E3A-7B4C-7DEF-8ABC-DEF012345678");
  CHECK(upper.has_value());
  CHECK(upper->to_string() == "018f2e3a-7b4c-7def-8abc-def012345678");
  CHECK(UUID::parse("00000000-0000-0000-0000-000000000000")->is_nil());

  const char *garbage[] = {
      "",
      "not a uuid",
      "018f2e3a7b4c7def8abcdef012345678",     // no hyphens, 32 chars
      "{018f2e3a-7b4c-7def-8abc-def012345678}", // braced
      "urn:uuid:018f2e3a-7b4c-7def-8abc-def012345678",
      "018f2e3a-7b4c-7def-8abc-def01234567",  // one short
      "018f2e3a-7b4c-7def-8abc-def0123456789", // one long
      " 018f2e3a-7b4c-7def-8abc-def01234567", // leading space, 36 chars
      "018f2e3a_7b4c-7def-8abc-def012345678", // wrong separator
      "018f2e3a-7b4c-7def-8abc-def01234567g", // g isn't hex
      "018f2e3a-7b4c-7def-8abc-def01234567-", // trailing hyphen
      "zzzzzzzz-zzzz-zzzz-zzzz-zzzzzzzzzzzz",
      "018f2e3a-7b4c-7def-8abc-def01234567\n",
  };
  for (const char *text : garbage)
    CHECK(!UUID::parse(text).has_value());
}

void test_threads_get_distinct_ordered_ids() {
  uuid::Generator g(11, [] { return std::int64_t{777000}; });
  std::vector<std::vector<UUID>> per_thread(4);
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; t++)
    threads.emplace_back([&, t] {
      for (int i = 0; i < 1000; i++)
        per_thread[static_cast<std::size_t>(t)].push_back(g.generate_v7());
    });
  for (auto &t : threads)
    t.join();
  std::set<UUID> all;
  for (const auto &ids : per_thread) {
    CHECK(strictly_increasing(ids));
    all.insert(ids.begin(), ids.end());
  }
  CHECK(all.size() == 4000);
}

void test_hash_and_ordering() {
  const UUID a = UUID::parse("018f2e3a-7b4c-7def-8abc-def012345678").value();
  const UUID b = UUID::parse("018f2e3a-7b4c-7def-8abc-def012345679").value();
  CHECK(a < b && b > a && a != b);
  std::unordered_set<UUID> set{a, b, a};
  CHECK(set.size() == 2 && set.contains(a));
}

int main() {
  printf("=== UUID tests ===\n\n");
  struct T {
    const char *n;
    void (*f)();
  };
  T tests[] = {
      {"shape_of_both_versions", test_shape_of_both_versions},
      {"v7_same_millisecond_is_strictly_increasing",
       test_v7_same_millisecond_is_strictly_increasing},
      {"v7_clock_going_backwards", test_v7_clock_going_backwards},
      {"v7_clock_out_of_range", test_v7_clock_out_of_range},
      {"seeded_is_reproducible", test_seeded_is_reproducible},
      {"os_entropy_does_not_repeat", test_os_entropy_does_not_repeat},
      {"parse_round_trips_and_rejects_garbage",
       test_parse_round_trips_and_rejects_garbage},
      {"threads_get_distinct_ordered_ids",
       test_threads_get_distinct_ordered_ids},
      {"hash_and_ordering", test_hash_and_ordering},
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
