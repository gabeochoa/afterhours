// A stored EntityQuery used to answer from the first result it ever
// materialized. These cases each change the world between terminal calls
// and require the next call to see that change. The field-edit case is the
// one that rules out a version stamp: get<T>() hands out a mutable
// reference, so no generation counter in the ECS can see the write.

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
  // The cache plumbing is not public any more, while the terminals people
  // actually call still spell the same way (checked by using them below).
  static_assert(!HasCachePlumbing<EntityQuery<>>);
  static_assert(!NamesOptions<EntityQuery<>>);

  // Create, merge, mark for cleanup, delete.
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
    // Pending temp entities stay invisible, exactly as a fresh query
    // would see them; the shortcut must stand down rather than leak one.
    CHECK(q.gen().size() == 1);
    ec.merge_entity_arrays();
    CHECK(q.gen().size() == 2);
    CHECK(q.has_values());

    // Only the cleanup boolean changes here. No version or mutation
    // generation moves when markIDForCleanup sets it.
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

  // Component and tag membership, in both directions.
  {
    EntityCollection ec;
    Entity &a = ec.createEntity();
    Entity &b = ec.createEntity();
    a.addComponent<Pos>();
    ec.cleanup();

    auto pos = EntityQuery(ec).whereHasComponent<Pos>();
    // Two required components take the membership-candidates seed, which
    // had its own cached list beside the result cache.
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

  // A field edit under a predicate. Nothing in the ECS observes this
  // write, and the entity must be able to enter as well as leave.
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

  // Singletons are ordinary merged entities to a query, and adding one
  // after the first run must show up.
  {
    EntityCollection ec;
    ec.cleanup();
    auto q = EntityQuery(ec).whereHasComponent<Settings>();
    CHECK(q.gen().empty());
    ec.add_singleton<Settings>();
    CHECK(q.gen().size() == 1);
  }

  // Limits are stateful filters. A rerun gets a fresh counter, and an
  // earlier terminal must not spend the limit the next one needs; on the
  // old code has_values() ran the pipeline directly and gen() then came
  // back short.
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
    // Editing the sort key reorders the next run too.
    ec.get_entities()[0]->get<Pos>().x = 99;
    CHECK(ordered.gen()[0].get().id == ec.get_entities()[0]->id);

    // The public Limit modification keeps working through add_mod, and a
    // custom stateful modification can clear itself in reset().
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

  // Seeds are captured narrowing, so they need the same fresh look as the
  // scan. A whereID seed holding a shared_ptr would otherwise keep a
  // deleted entity looking alive.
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

  // Indexed seeds follow the index contract: entity entry is automatic,
  // and a write to the indexed field needs invalidate_indexes(), after
  // which the next run must pick the change up.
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

  // Filters added after a run apply to the next one, a result vector the
  // caller kept is the snapshot spelling, and gen_with_options still
  // compiles and means what its option says every time.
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

    // Streaming and extreme terminals share the fresh-run rule.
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
