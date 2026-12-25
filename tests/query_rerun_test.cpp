#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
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
#define CHECK(expr) check((expr), #expr, __LINE__)

struct Pos : BaseComponent {
  int x = 0;
  Pos() = default;
  explicit Pos(int x_) : x(x_) {}
};
struct Vel : BaseComponent {};
struct Settings : BaseComponent {};
struct Child : BaseComponent {
  int parent = 0;
  Child() = default;
  explicit Child(int p) : parent(p) {}
};

template <typename Q>
concept HasCachePlumbing = requires(Q &q) { q.values_ignore_cache({}); };
template <typename Q>
concept NamesOptions = requires { typename Q::UnderlyingOptions; };

static std::vector<int> ids_of(const RefEntities &ents) {
  std::vector<int> ids;
  for (const Entity &e : ents)
    ids.push_back(e.id);
  return ids;
}

int main() {
  static_assert(!HasCachePlumbing<EntityQuery<>>);
  static_assert(!NamesOptions<EntityQuery<>>);

  {
    EntityCollection ec;
    Entity &a = ec.createEntity();
    a.addComponent<Pos>(1);
    ec.cleanup();

    auto q = EntityQuery(ec).whereHasComponent<Pos>();
    CHECK(q.gen().size() == 1);
    CHECK(q.gen_count() == 1);

    Entity &b = ec.createEntity();
    b.addComponent<Pos>(2);
    CHECK(q.gen().size() == 1);
    ec.merge_entity_arrays();
    CHECK(q.gen().size() == 2);
    CHECK(q.has_values());

    auto live = EntityQuery(ec).whereNotMarkedForCleanup();
    CHECK(live.gen().size() == 2);
    ec.markIDForCleanup(b.id);
    CHECK(live.gen().size() == 1);
    ec.cleanup();
    CHECK(q.gen().size() == 1);
    CHECK(q.gen_ids() == std::vector<int>{a.id});

    ec.markIDForCleanup(a.id);
    ec.cleanup();
    CHECK(q.gen().empty());
    CHECK(q.is_empty());
    CHECK(!q.gen_first().has_value());
  }

  {
    EntityCollection ec;
    Entity &a = ec.createEntity();
    Entity &b = ec.createEntity();
    a.addComponent<Pos>();
    ec.cleanup();

    auto pos = EntityQuery(ec).whereHasComponent<Pos>();
    auto both = EntityQuery(ec).whereHasComponent<Pos, Vel>();
    auto tagged = EntityQuery(ec).whereHasTag(TagId{3});
    CHECK(pos.gen().size() == 1);
    CHECK(both.gen().empty());
    CHECK(tagged.gen().empty());

    b.addComponent<Pos>();
    a.addComponent<Vel>();
    a.enableTag(TagId{3});
    CHECK(pos.gen().size() == 2);
    CHECK(ids_of(both.gen()) == std::vector<int>{a.id});
    CHECK(ids_of(tagged.gen()) == std::vector<int>{a.id});

    a.removeComponent<Vel>();
    a.disableTag(TagId{3});
    b.removeComponent<Pos>();
    CHECK(pos.gen().size() == 1);
    CHECK(both.gen().empty());
    CHECK(tagged.gen().empty());
  }

  {
    EntityCollection ec;
    Entity &a = ec.createEntity();
    a.addComponent<Pos>(1);
    Entity &b = ec.createEntity();
    b.addComponent<Pos>(9);
    ec.cleanup();

    auto far = EntityQuery(ec).whereComponentAndLambda<Pos>(
        [](const Pos &p) { return p.x > 5; });
    auto exact = EntityQuery(ec).whereFieldHasValue(&Pos::x, 1);
    CHECK(ids_of(far.gen()) == std::vector<int>{b.id});
    CHECK(ids_of(exact.gen()) == std::vector<int>{a.id});

    a.get<Pos>().x = 8;
    b.get<Pos>().x = 1;
    CHECK(ids_of(far.gen()) == std::vector<int>{a.id});
    CHECK(ids_of(exact.gen()) == std::vector<int>{b.id});
    CHECK(far.gen_count() == 1);
  }

  {
    EntityCollection ec;
    ec.cleanup();
    auto q = EntityQuery(ec).whereHasComponent<Settings>();
    CHECK(q.gen().empty());
    ec.add_singleton<Settings>();
    CHECK(q.gen().size() == 1);
  }

  {
    EntityCollection ec;
    for (int i = 0; i < 5; ++i)
      ec.createEntity().addComponent<Pos>(i);
    ec.cleanup();

    auto q = EntityQuery(ec).whereHasComponent<Pos>().take(2);
    CHECK(q.gen().size() == 2);
    CHECK(q.gen().size() == 2);
    CHECK(q.gen_count() == 2);
    CHECK(q.gen().size() == 2);

    auto probed = EntityQuery(ec).whereHasComponent<Pos>().take(2);
    CHECK(probed.has_values());
    CHECK(probed.gen().size() == 2);
    CHECK(probed.gen_first().has_value());
    CHECK(probed.gen().size() == 2);
    CHECK(probed.gen_ids().size() == 2);

    auto ordered = EntityQuery(ec)
                       .whereHasComponent<Pos>()
                       .orderByLambda([](const Entity &l, const Entity &r) {
                         return l.get<Pos>().x > r.get<Pos>().x;
                       })
                       .take(2);
    CHECK(ids_of(ordered.gen()) == ids_of(ordered.gen()));
    ec.get_entities()[0]->get<Pos>().x = 99;
    CHECK(ordered.gen()[0].get().id == ec.get_entities()[0]->id);

    EntityQuery<> limited(ec);
    limited.add_mod(new EntityQuery<>::Limit(1));
    CHECK(limited.gen().size() == 1);
    CHECK(limited.gen().size() == 1);

    struct FirstOnly : EntityQuery<>::Modification {
      mutable bool spent = false;
      bool operator()(const Entity &) const override {
        if (spent)
          return false;
        spent = true;
        return true;
      }
      void reset() override { spent = false; }
    };
    EntityQuery<> custom(ec);
    custom.add_mod(new FirstOnly());
    CHECK(custom.gen().size() == 1);
    CHECK(custom.gen().size() == 1);
  }

  {
    EntityCollection ec;
    Entity &a = ec.createEntity();
    a.addComponent<Pos>();
    ec.cleanup();
    const int id = a.id;

    auto q = EntityQuery(ec).whereID(id);
    CHECK(q.gen().size() == 1);
    ec.markIDForCleanup(id);
    ec.cleanup();
    CHECK(q.gen().empty());
  }

  {
    EntityCollection ec;
    ec.add_index<Child>([](const Child &c) { return c.parent; });
    Entity &a = ec.createEntity();
    a.addComponent<Child>(7);
    Entity &b = ec.createEntity();
    b.addComponent<Child>(8);
    ec.cleanup();

    auto q = EntityQuery(ec).whereIndexed<Child>(7);
    CHECK(ids_of(q.gen()) == std::vector<int>{a.id});

    Entity &c = ec.createEntity();
    c.addComponent<Child>(7);
    ec.merge_entity_arrays();
    CHECK(q.gen().size() == 2);

    b.get<Child>().parent = 7;
    a.get<Child>().parent = 8;
    ec.invalidate_indexes();
    const auto got = ids_of(q.gen());
    CHECK(got.size() == 2);
    CHECK(got[0] != a.id && got[1] != a.id);
  }

  {
    EntityCollection ec;
    for (int i = 0; i < 4; ++i)
      ec.createEntity().addComponent<Pos>(i);
    ec.cleanup();

    auto q = EntityQuery(ec).whereHasComponent<Pos>();
    const RefEntities kept = q.gen();
    CHECK(kept.size() == 4);
    ec.createEntity().addComponent<Pos>(4);
    ec.merge_entity_arrays();
    CHECK(kept.size() == 4);
    CHECK(q.gen().size() == 5);

    q.whereComponentAndLambda<Pos>([](const Pos &p) { return p.x < 2; });
    CHECK(q.gen().size() == 2);
    CHECK(q.gen_with_options({}).size() == 2);
    CHECK(q.gen_with_options({.stop_on_first = true}).size() == 1);
    CHECK(q.gen_with_options({}).size() == 2);

    RefEntities scratch;
    CHECK(q.gen_into(scratch).size() == 2);
    ec.get_entities()[2]->get<Pos>().x = 0;
    CHECK(q.gen_into(scratch).size() == 3);

    int seen = 0;
    q.for_each_stream([&](const Entity &) { ++seen; });
    CHECK(seen == 3);
    ec.get_entities()[2]->get<Pos>().x = 9;
    seen = 0;
    q.for_each_stream([&](const Entity &) { ++seen; });
    CHECK(seen == 2);
    auto smallest = q.gen_min_by(
        [](const Entity &e) { return e.get<Pos>().x; });
    CHECK(smallest.has_value() && smallest.asE().get<Pos>().x == 0);
  }

  std::printf("query_rerun_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
