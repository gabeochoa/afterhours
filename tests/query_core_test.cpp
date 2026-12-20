// EntityQueryCore plus built-in mods as ordered data.
//
// What can break here is position and compatibility. A filter list that
// quietly reorders itself still returns plausible entities, and take() is
// where that shows: take-then-filter and filter-then-take are different
// questions, as are take-then-sort and sort-then-take. The rest pins the
// public nested mod spellings, a CRTP custom query with its own Modification,
// and whereIndexed.
//
// SKIP_ENTITY_QUERY_MODIFICATIONS is defined on purpose. It used to select a
// second, duplicated implementation that had no whereIndexed at all; now it
// is accepted and does nothing, so everything below must work with it set.

#define SKIP_ENTITY_QUERY_MODIFICATIONS
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
#include <type_traits>
#include <utility>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

struct Alpha : BaseComponent {
  int score = 0;
  int group = 0;
};
struct Bravo : BaseComponent {};
struct Charlie : BaseComponent {};

// The custom_queries example shape, plus inherited constructors so a test can
// point it at its own collection.
struct CustomQuery : EntityQuery<CustomQuery> {
  using EntityQuery<CustomQuery>::EntityQuery;

  struct ScoreAtLeast : EntityQuery::Modification {
    int score;
    explicit ScoreAtLeast(int s) : score(s) {}
    bool operator()(const Entity &entity) const override {
      return entity.has<Alpha>() && entity.get<Alpha>().score >= score;
    }
  };

  CustomQuery &score_at_least(int score) {
    return add_mod(new ScoreAtLeast(score));
  }
};

// One core, one set of nested types, whatever the fluent type is.
static_assert(std::is_same_v<EntityQuery<>::Modification,
                             EntityQuery<CustomQuery>::Modification>);
static_assert(
    std::is_same_v<EntityQuery<>::WhereID, EntityQuery<CustomQuery>::WhereID>);
static_assert(std::is_same_v<EntityQuery<>::WhereHasComponent<Alpha, Bravo>,
                             EntityQuery<CustomQuery>::WhereHasComponent<Alpha, Bravo>>);
static_assert(std::is_same_v<EntityQuery<>::QueryOptions,
                             EntityQueryCore::QueryOptions>);
static_assert(sizeof(EntityQuery<>) == sizeof(EntityQueryCore));
static_assert(sizeof(EntityQuery<>) <= 200);

// CRTP still does the one job it is left with.
static_assert(std::is_same_v<decltype(std::declval<CustomQuery &>().take(1)),
                             CustomQuery &>);
static_assert(
    std::is_same_v<decltype(std::declval<CustomQuery &>().whereHasComponent<Alpha>()),
                   CustomQuery &>);
static_assert(
    std::is_same_v<decltype(std::declval<CustomQuery &>().score_at_least(1)),
                   CustomQuery &>);

static std::vector<int> scores_of(const RefEntities &entities) {
  std::vector<int> scores;
  for (const Entity &e : entities)
    scores.push_back(e.get<Alpha>().score);
  return scores;
}

int main() {
  // take() position, against a tag filter. A component filter would not show
  // it: membership seeding narrows the pool before any mod runs, which was
  // already true before the core split.
  {
    EntityCollection ec;
    for (int i = 0; i < 6; i++) {
      Entity &e = ec.createEntity();
      e.addComponent<Alpha>().score = i;
      if (i % 2 == 1)
        e.enableTag(TagId{3});
    }
    ec.cleanup();

    // First two entities are 0 and 1, and only 1 is tagged.
    CHECK((scores_of(EntityQuery(ec).take(2).whereHasTag(TagId{3}).gen()) ==
           std::vector<int>{1}));
    CHECK((scores_of(EntityQuery(ec).whereHasTag(TagId{3}).take(2).gen()) ==
           std::vector<int>{1, 3}));
    CHECK(EntityQuery(ec).take(0).gen().empty());
    CHECK(EntityQuery(ec).take(-1).gen().empty());
    CHECK(EntityQuery(ec).first().gen().size() == 1);

    // The same question either side of a sort.
    auto by_score_desc = [](const Entity &a, const Entity &b) {
      return a.get<Alpha>().score > b.get<Alpha>().score;
    };
    CHECK((scores_of(EntityQuery(ec).take(2).orderByLambda(by_score_desc).gen()) ==
           std::vector<int>{1, 0}));
    CHECK((scores_of(EntityQuery(ec).orderByLambda(by_score_desc).take(2).gen()) ==
           std::vector<int>{5, 4}));
    // A post-sort filter after a post-sort take.
    CHECK((scores_of(EntityQuery(ec)
                         .orderByLambda(by_score_desc)
                         .take(3)
                         .whereHasTag(TagId{3})
                         .gen()) == std::vector<int>{5, 3}));

    // Re-running one query still sees a spent take(), as it always has.
    auto spent = EntityQuery(ec).take(2);
    CHECK(spent.gen().size() == 2);
    CHECK(spent.values_ignore_cache({}).empty());

    // A copy taken before the run has its own count now. It used to share the
    // Limit through a shared_ptr, so the second query came back empty.
    auto original = EntityQuery(ec).take(2);
    auto copy = original;
    CHECK(original.gen().size() == 2);
    CHECK(copy.gen().size() == 2);
  }

  // Every built-in kind, and the lambdas that stay lambdas.
  {
    EntityCollection ec;
    std::vector<EntityID> ids;
    for (int i = 0; i < 5; i++) {
      Entity &e = ec.createEntity();
      Alpha &a = e.addComponent<Alpha>();
      a.score = i * 10;
      a.group = i % 2;
      if (i < 3)
        e.addComponent<Bravo>();
      if (i == 1)
        e.addComponent<Charlie>();
      if (i < 2)
        e.enableTag(TagId{1});
      if (i > 0 && i < 3)
        e.enableTag(TagId{2});
      ids.push_back(e.id);
    }
    ec.cleanup();
    ec.get_entities()[4]->cleanup = true;

    CHECK(EntityQuery(ec).whereID(ids[2]).gen().size() == 1);
    auto seeded = EntityQuery(ec);
    seeded.seed_from_id(ids[2]);
    CHECK(seeded.gen().size() == 1);
    CHECK(EntityQuery(ec).whereID(999999).gen().empty());
    CHECK(EntityQuery(ec).whereNotID(ids[2]).gen().size() == 4);
    CHECK(EntityQuery(ec).whereMarkedForCleanup().gen().size() == 1);
    CHECK(EntityQuery(ec).whereNotMarkedForCleanup().gen().size() == 4);
    CHECK(EntityQuery(ec).whereHasComponent<Alpha, Bravo>().gen().size() == 3);
    CHECK(EntityQuery(ec).whereHasComponent<Alpha, Bravo, Charlie>().gen().size() == 1);
    CHECK(EntityQuery(ec).whereMissingComponent<Bravo>().gen().size() == 2);

    TagBitset both;
    both.set(1);
    both.set(2);
    CHECK(EntityQuery(ec).whereHasTag(TagId{1}).gen().size() == 2);
    CHECK(EntityQuery(ec).whereHasAllTags(both).gen().size() == 1);
    CHECK(EntityQuery(ec).whereHasAnyTag(both).gen().size() == 3);
    CHECK(EntityQuery(ec).whereHasNoTags(both).gen().size() == 2);

    auto even_score = [](const Entity &e) {
      return e.get<Alpha>().score % 20 == 0;
    };
    CHECK(EntityQuery(ec).whereLambda(even_score).gen().size() == 3);
    CHECK(EntityQuery(ec).whereLambdaIf(false, even_score).gen().size() == 5);
    CHECK(EntityQuery(ec).whereLambdaIf(true, even_score).gen().size() == 3);
    CHECK(EntityQuery(ec).whereLambdaExistsAndTrue({}).gen().size() == 5);
    CHECK(EntityQuery(ec).whereLambdaExistsAndTrue(even_score).gen().size() == 3);
    CHECK(EntityQuery(ec)
              .whereComponentAndLambda<Alpha>(
                  [](const Alpha &a) { return a.score >= 30; })
              .gen()
              .size() == 2);
    CHECK(EntityQuery(ec).whereFieldHasValue(&Alpha::group, 1).gen().size() == 2);

    // Terminals that moved to the core with the state.
    CHECK(EntityQuery(ec).whereHasComponent<Bravo>().gen_count() == 3);
    CHECK(EntityQuery(ec).whereHasComponent<Bravo>().has_values());
    CHECK(EntityQuery(ec).whereID(999999).is_empty());
    CHECK(EntityQuery(ec).whereHasComponent<Charlie>().gen_first_id() == ids[1]);
    CHECK(EntityQuery(ec).whereHasComponent<Bravo>().gen_ids().size() == 3);
    CHECK(EntityQuery(ec).whereHasComponent<Bravo>().gen_handles().size() == 3);
    CHECK(EntityQuery(ec).whereHasComponent<Bravo>().gen_as<Alpha>().size() == 3);
    int streamed = 0;
    EntityQuery(ec).whereHasComponent<Bravo>().for_each_stream(
        [&streamed](Entity &) { streamed++; });
    CHECK(streamed == 3);

    // whereIndexed under SKIP_ENTITY_QUERY_MODIFICATIONS, which used to not
    // compile at all.
    ec.add_index<Alpha>([](const Alpha &a) { return a.group; });
    CHECK(EntityQuery(ec).whereIndexed<Alpha>(1).gen().size() == 2);
    CHECK(EntityQuery(ec).whereIndexed<Alpha>(1).take(1).gen().size() == 1);
    CHECK(EntityQuery(ec).whereIndexed<Alpha>(7).gen().empty());
  }

  // The public nested spellings still build and still register, including a
  // mod written against one query type used on another.
  {
    EntityCollection ec;
    std::vector<EntityID> ids;
    for (int i = 0; i < 4; i++) {
      Entity &e = ec.createEntity();
      e.addComponent<Alpha>().score = i;
      if (i < 2)
        e.addComponent<Bravo>();
      if (i == 0)
        e.enableTag(TagId{4});
      ids.push_back(e.id);
    }
    ec.cleanup();

    CHECK(EntityQuery(ec).add_mod(new EntityQuery<>::WhereID(ids[1])).gen().size() == 1);
    CHECK(EntityQuery(ec)
              .add_mod(new EntityQuery<>::Not(new EntityQuery<>::WhereID(ids[1])))
              .gen()
              .size() == 3);
    CHECK(EntityQuery(ec).add_mod(new EntityQuery<>::Limit(2)).gen().size() == 2);
    CHECK(EntityQuery(ec)
              .add_mod(new EntityQuery<>::WhereHasComponent<Alpha, Bravo>())
              .gen()
              .size() == 2);
    CHECK(EntityQuery(ec)
              .add_mod(new EntityQuery<>::WhereMarkedForCleanup())
              .gen()
              .empty());
    CHECK(EntityQuery(ec)
              .add_mod(new EntityQuery<>::WhereHasTag(TagId{4}))
              .gen()
              .size() == 1);
    TagBitset mask;
    mask.set(4);
    CHECK(EntityQuery(ec).add_mod(new EntityQuery<>::WhereHasAllTags(mask)).gen().size() == 1);
    CHECK(EntityQuery(ec).add_mod(new EntityQuery<>::WhereHasAnyTag(mask)).gen().size() == 1);
    CHECK(EntityQuery(ec).add_mod(new EntityQuery<>::WhereHasNoTags(mask)).gen().size() == 3);
    CHECK(EntityQuery(ec)
              .add_mod(new EntityQuery<>::WhereLambda(
                  [](const Entity &e) { return e.get<Alpha>().score > 1; }))
              .gen()
              .size() == 2);

    EntityQuery<>::OrderByLambda by_score(
        [](const Entity &a, const Entity &b) {
          return a.get<Alpha>().score < b.get<Alpha>().score;
        });
    CHECK(by_score(*ec.get_entities()[0], *ec.get_entities()[1]));
    CHECK(!by_score(*ec.get_entities()[1], *ec.get_entities()[0]));

    // CRTP: the custom mod in a chain with built-ins either side of it.
    CHECK((scores_of(CustomQuery(ec).score_at_least(1).take(2).gen()) ==
           std::vector<int>{1, 2}));
    CHECK((scores_of(CustomQuery(ec).take(2).score_at_least(1).gen()) ==
           std::vector<int>{1}));
    CHECK(CustomQuery(ec)
              .whereHasComponent<Bravo>()
              .score_at_least(1)
              .gen()
              .size() == 1);
    // A Modification from the custom type on a plain query.
    CHECK(EntityQuery(ec)
              .add_mod(new CustomQuery::ScoreAtLeast(3))
              .gen()
              .size() == 1);
  }

  std::printf("query_core_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
