// Two query costs that were hiding in plain sight. Ordered take(n) sorted
// the whole set to keep its first few, and gen_random() fell back to
// rand() % size in the profile that exists to keep <random> out.
//
// This file is the no-random profile. query_random_enabled_test.cpp is the
// same surface built with -DAFTER_HOURS_ENABLE_RANDOM, the way
// random_engine_test is spelled, so both arms really compile.

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/core/query_random.h>

#include <algorithm>
#include <cstdio>
#include <thread>
#include <vector>

using namespace afterhours;

#if AFTER_HOURS_RANDOM_ENABLED
#error "this test is the no-random profile; see query_random_enabled_test"
#endif

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

struct Score : BaseComponent {
  int value = 0;
  Score() = default;
  explicit Score(int v) : value(v) {}
};

static std::vector<int> ids_of(const RefEntities &ents) {
  std::vector<int> ids;
  for (const Entity &e : ents)
    ids.push_back(e.id);
  return ids;
}

static bool by_value(const Entity &a, const Entity &b) {
  return a.get<Score>().value < b.get<Score>().value;
}

// Values repeat heavily on purpose, and they arrive out of id order, so a
// take() boundary usually falls inside a tie.
static EntityCollection make(int count, int distinct) {
  EntityCollection ec;
  for (int i = 0; i < count; ++i)
    ec.createEntity().addComponent<Score>((i * 37 + 11) % distinct);
  ec.cleanup();
  return ec;
}

int main() {
  // The claim: an ordered take is the prefix of the full ordered result,
  // same entities and same order, across sizes and through ties.
  for (int count : {0, 1, 2, 7, 64, 500}) {
    for (int distinct : {1, 3, 1000}) {
      EntityCollection ec = make(count, distinct);
      const auto full = ids_of(EntityQuery(ec)
                                   .whereHasComponent<Score>()
                                   .orderByLambda(by_value)
                                   .gen());
      CHECK(full.size() == static_cast<std::size_t>(count));
      for (int n : {-3, 0, 1, 2, 5, 63, 64, 65, 1000}) {
        const auto got = ids_of(EntityQuery(ec)
                                    .whereHasComponent<Score>()
                                    .orderByLambda(by_value)
                                    .take(n)
                                    .gen());
        const std::size_t keep =
            n <= 0 ? 0
                   : std::min(full.size(), static_cast<std::size_t>(n));
        CHECK(got == std::vector<int>(full.begin(), full.begin() + keep));
      }
      // first() is take(1), and gen_first() has to agree with both, ties
      // included. On main min_element took the first tied entity it met
      // while std::sort put whichever one it liked in front.
      if (count > 0) {
        CHECK(ids_of(EntityQuery(ec)
                         .whereHasComponent<Score>()
                         .orderByLambda(by_value)
                         .first()
                         .gen()) == std::vector<int>{full[0]});
        auto one = EntityQuery(ec)
                       .whereHasComponent<Score>()
                       .orderByLambda(by_value)
                       .gen_first();
        CHECK(one.has_value() && one.asE().id == full[0]);
      }
    }
  }

  // Ties specifically: everything equal means the answer keeps iteration
  // order, and the cut keeps the earliest rather than the sort's
  // favourites. A recycled id is the case that tells iteration order apart
  // from id order, and gen_min_by() has always promised the former.
  {
    EntityCollection ec = make(50, 1);
    std::vector<int> expected;
    for (const auto &e : ec.get_entities())
      expected.push_back(e->id);
    const auto got = ids_of(EntityQuery(ec)
                                .whereHasComponent<Score>()
                                .orderByLambda(by_value)
                                .take(6)
                                .gen());
    CHECK(got == std::vector<int>(expected.begin(), expected.begin() + 6));

    EntityCollection recycled;
    Entity &a = recycled.createEntity();
    a.addComponent<Score>(1);
    Entity &b = recycled.createEntity();
    b.addComponent<Score>(1);
    recycled.cleanup();
    const int recycled_id = a.id;
    recycled.markIDForCleanup(a.id);
    recycled.cleanup();
    Entity &c = recycled.createEntity();
    c.addComponent<Score>(1);
    recycled.merge_entity_arrays();
    CHECK(c.id == recycled_id); // smaller id, later in iteration order
    CHECK(ids_of(EntityQuery(recycled)
                     .whereHasComponent<Score>()
                     .orderByLambda(by_value)
                     .gen()) == std::vector<int>({b.id, c.id}));
    auto extreme = EntityQuery(recycled)
                       .whereHasComponent<Score>()
                       .gen_min_by([](const Entity &e) {
                         return e.get<Score>().value;
                       });
    CHECK(extreme.has_value() && extreme.asE().id == b.id);
  }

  // A filter after the sort can reject the best candidates, so that shape
  // must not take the fast path. Rejection is heavy here: a partial sort of
  // two would have nothing left to keep.
  {
    EntityCollection ec;
    for (int i = 0; i < 100; ++i)
      ec.createEntity().addComponent<Score>(i);
    ec.cleanup();
    const auto got = EntityQuery(ec)
                         .whereHasComponent<Score>()
                         .orderByLambda(by_value)
                         .whereLambda([](const Entity &e) {
                           return e.get<Score>().value >= 90;
                         })
                         .take(2)
                         .gen();
    CHECK(got.size() == 2);
    CHECK(got[0].get().get<Score>().value == 90);
    CHECK(got[1].get().get<Score>().value == 91);

    // Several limits keep the fewest, in either order.
    CHECK(EntityQuery(ec)
              .whereHasComponent<Score>()
              .orderByLambda(by_value)
              .take(10)
              .take(3)
              .gen()
              .size() == 3);
    CHECK(EntityQuery(ec)
              .whereHasComponent<Score>()
              .orderByLambda(by_value)
              .take(3)
              .take(10)
              .gen()
              .size() == 3);

    // A limit before the sort still limits the scan, and an unordered take
    // still takes scan order. Neither one is an ordered terminal limit.
    const auto pre = EntityQuery(ec)
                         .whereHasComponent<Score>()
                         .take(4)
                         .orderByLambda([](const Entity &a, const Entity &b) {
                           return a.get<Score>().value > b.get<Score>().value;
                         })
                         .gen();
    CHECK(pre.size() == 4);
    CHECK(pre[0].get().get<Score>().value == 3);
    const auto unordered =
        EntityQuery(ec).whereHasComponent<Score>().take(4).gen();
    CHECK(unordered.size() == 4);
    CHECK(unordered[0].get().id == ec.get_entities()[0]->id);
    CHECK(unordered[3].get().id == ec.get_entities()[3]->id);

    // Descending order, a pre-sort filter, and terminals other than gen().
    const auto desc = ids_of(EntityQuery(ec)
                                 .whereComponentAndLambda<Score>(
                                     [](const Score &s) { return s.value % 2 == 0; })
                                 .orderByMax([](const Entity &e) {
                                   return e.get<Score>().value;
                                 })
                                 .take(3)
                                 .gen());
    const auto desc_full = ids_of(EntityQuery(ec)
                                      .whereComponentAndLambda<Score>(
                                          [](const Score &s) { return s.value % 2 == 0; })
                                      .orderByMax([](const Entity &e) {
                                        return e.get<Score>().value;
                                      })
                                      .gen());
    CHECK(desc == std::vector<int>(desc_full.begin(), desc_full.begin() + 3));
    CHECK(EntityQuery(ec)
              .whereHasComponent<Score>()
              .orderByLambda(by_value)
              .take(5)
              .gen_count() == 5);
    int seen = 0;
    EntityQuery(ec)
        .whereHasComponent<Score>()
        .orderByLambda(by_value)
        .take(5)
        .for_each([&](Entity &) { ++seen; });
    CHECK(seen == 5);
  }

  // Unbiased means the leftover draws get rejected, which is checkable
  // exactly with scripted draws instead of a distribution test that flakes.
  // For 3, (2^64 - 3) % 3 is 1, so a draw of 0 must be thrown away.
  {
    std::vector<std::uint64_t> draws{0, 0, 5};
    std::size_t i = 0;
    const std::size_t got =
        detail::unbiased_index(3, [&] { return draws[i++]; });
    CHECK(got == 2);
    CHECK(i == 3);

    // Powers of two divide evenly, so nothing is ever rejected.
    i = 0;
    draws = {0, 7, 8};
    CHECK(detail::unbiased_index(8, [&] { return draws[i++]; }) == 0);
    CHECK(i == 1);
    CHECK(detail::unbiased_index(1, [] { return std::uint64_t{123}; }) == 0);

    // Every residue stays reachable, and the generator itself is a plain
    // deterministic stream per seed.
    detail::QueryRandom a(42), b(42), c(43);
    std::vector<std::uint64_t> sa, sb, sc;
    for (int k = 0; k < 8; ++k) {
      sa.push_back(a.next());
      sb.push_back(b.next());
      sc.push_back(c.next());
    }
    CHECK(sa == sb);
    CHECK(sa != sc);
    detail::QueryRandom rng(7);
    std::vector<int> hit(10, 0);
    for (int k = 0; k < 10000; ++k)
      hit[detail::unbiased_index(10, [&] { return rng.next(); })]++;
    CHECK(std::all_of(hit.begin(), hit.end(), [](int n) { return n > 500; }));
  }

  // gen_random() with no RandomEngine compiled in: always a member, empty
  // stays empty, and it isn't quietly returning the first entity.
  {
    EntityCollection ec = make(20, 20);
    std::vector<int> seen;
    for (int i = 0; i < 200; ++i) {
      auto pick = EntityQuery(ec).whereHasComponent<Score>().gen_random();
      CHECK(pick.has_value());
      if (pick)
        seen.push_back(pick.asE().id);
    }
    std::sort(seen.begin(), seen.end());
    seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
    CHECK(seen.size() > 10);
    EntityCollection bare;
    CHECK(!EntityQuery(bare).gen_random().has_value());
  }

  // Concurrent worlds, each on its owning thread. rand() shared one piece
  // of process state across all of these; the picks also have to stay
  // inside the collection that asked.
  {
    constexpr int threads = 4;
    std::vector<std::vector<int>> results(threads);
    std::vector<int> ok(threads, 0);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) {
      pool.emplace_back([&, t] {
        EntityCollection ec;
        for (int i = 0; i < 30; ++i)
          ec.createEntity().addComponent<Score>(i);
        ec.cleanup();
        std::vector<int> mine;
        for (const auto &e : ec.get_entities())
          mine.push_back(e->id);
        bool good = true;
        for (int i = 0; i < 500; ++i) {
          auto pick = EntityQuery(ec).whereHasComponent<Score>().gen_random();
          good = good && pick.has_value() &&
                 std::find(mine.begin(), mine.end(), pick.asE().id) != mine.end();
          if (pick)
            results[t].push_back(pick.asE().get<Score>().value);
        }
        ok[t] = good ? 1 : 0;
      });
    }
    for (auto &th : pool)
      th.join();
    // Joined first, so the checks below aren't racing the writers.
    for (int t = 0; t < threads; ++t) {
      CHECK(ok[t] == 1);
      CHECK(results[t].size() == 500);
    }
    // Separate streams, so two threads don't walk the same sequence.
    CHECK(results[0] != results[1]);
  }

  std::printf("query_partial_sort_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
