#define AFTERHOURS_ENABLE_PROFILING 1

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/profiling.h>

#include <cstdio>
#include <thread>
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
  explicit Pos(int v) : x(v) {}
};
struct Vel : BaseComponent {};

static const EcsComponentAccess *access_for(const EcsCounters &ecs,
                                            ComponentID id) {
  for (const auto &c : ecs.components)
    if (c.component == id)
      return &c;
  return nullptr;
}

int main() {
  EntityCollection ec;
  for (int i = 0; i < 4; ++i)
    ec.createEntity().addComponent<Pos>(i);
  ec.cleanup();

  profiling::Collector collector({.sample_process = false});
  CHECK(collector.start());

  Entity &first = *ec.get_entities()[0];
  const Entity &first_const = first;
  (void)first.get<Pos>();
  (void)first.get<Pos>();
  (void)first_const.get<Pos>();
  CHECK(first.has<Pos>());
  CHECK(!first.has<Vel>());
  CHECK(first.has<Vel>() == false);

  CHECK(EntityQuery(ec).gen().size() == 4);          // 1 query, 4 results
  CHECK(EntityQuery(ec).has_values());               // 1 query, 1 result
  CHECK(EntityQuery(ec).gen_count() == 4);           // streamed
  CHECK(EntityQuery(ec)
            .gen_min_by([](const Entity &e) { return e.id; })
            .has_value());                           // 1 query, 1 result
  int seen = 0;
  EntityQuery(ec).for_each_stream([&](const Entity &) { ++seen; });
  CHECK(seen == 4);
  auto stored = EntityQuery(ec);
  CHECK(stored.gen().size() == 4);
  CHECK(stored.gen().size() == 4);

  CHECK(collector.snapshot().ecs.total == EcsCounterTotals{});
  collector.end_frame(10);
  {
    const auto ecs = collector.snapshot().ecs;
    CHECK(ecs.total.queries == 6);
    CHECK(ecs.total.query_results == 4 + 1 + 4 + 1 + 4 + 4);
    CHECK(ecs.total.component_gets == 3);
    CHECK(ecs.total.component_has_checks == 3);
    CHECK(ecs.total.merges == 0);
    CHECK(ecs.last_frame == ecs.total);
    const auto *pos = access_for(ecs, components::get_type_id<Pos>());
    const auto *vel = access_for(ecs, components::get_type_id<Vel>());
    CHECK(pos && pos->gets == 3 && pos->has_checks == 1);
    CHECK(vel && vel->gets == 0 && vel->has_checks == 2);
    CHECK(ecs.components.size() == 2);
  }

  Entity &extra = ec.createEntity();
  Entity &doomed = ec.createEntity();
  doomed.cleanup = true;
  (void)extra;
  ec.merge_entity_arrays();
  ec.merge_entity_arrays();
  CHECK(EntityQuery(ec).gen().size() == 5);
  collector.end_frame(10);
  {
    const auto ecs = collector.snapshot().ecs;
    CHECK(ecs.total.merges == 1);
    CHECK(ecs.total.merged_temp_entities == 2);
    CHECK(ecs.total.queries == 7);
    CHECK(ecs.last_frame.merges == 1);
    CHECK(ecs.last_frame.merged_temp_entities == 2);
    CHECK(ecs.last_frame.queries == 1);
    CHECK(ecs.last_frame.query_results == 5);
    CHECK(ecs.last_frame.component_gets == 0);
  }

  CHECK(EntityQuery(ec).whereHasComponent<Pos>().gen().size() == 4);
  CHECK(EntityQuery(ec)
            .whereComponentAndLambda<Pos>([](const Pos &p) { return p.x > 1; })
            .gen()
            .size() == 2);
  collector.end_frame(10);
  {
    const auto ecs = collector.snapshot().ecs;
    CHECK(ecs.last_frame.queries == 2);
    CHECK(ecs.last_frame.query_results == 6);
    CHECK(ecs.last_frame.component_has_checks == 8);
    CHECK(ecs.last_frame.component_gets == 4);
  }

  const auto by_id_desc = [](const Entity &a, const Entity &b) {
    return a.id > b.id;
  };
  CHECK(EntityQuery(ec).orderByLambda(by_id_desc).gen_count() == 5);
  CHECK(EntityQuery(ec).orderByLambda(by_id_desc).gen_first().has_value());
  CHECK(EntityQuery(ec)
            .whereLambda([](const Entity &) { return false; })
            .gen()
            .empty());
  collector.end_frame(10);
  CHECK(collector.snapshot().ecs.last_frame.queries == 3);
  CHECK(collector.snapshot().ecs.last_frame.query_results == 6);

  collector.stop();
  CHECK(EntityQuery(ec).gen().size() == 5);
  (void)first.get<Pos>();
  CHECK(collector.start());
  collector.end_frame(10);
  CHECK(collector.snapshot().ecs.last_frame == EcsCounterTotals{});

  collector.reset();
  CHECK(collector.recording());
  CHECK(collector.snapshot().ecs.total == EcsCounterTotals{});
  CHECK(collector.snapshot().ecs.components.empty());
  collector.stop();

  {
    profiling::Collector a({.sample_process = false});
    profiling::Collector b({.sample_process = false});
    CHECK(a.start());
    CHECK(EntityQuery(ec).gen().size() == 5);
    CHECK(b.start());
    CHECK(EntityQuery(ec).gen().size() == 5);
    (void)first.get<Pos>();
    a.end_frame(10);
    CHECK(b.snapshot().ecs.total.queries == 0); // b hasn't finished a frame
    b.end_frame(10);
    CHECK(a.snapshot().ecs.total.queries == 2);
    CHECK(b.snapshot().ecs.total.queries == 1);
    CHECK(b.snapshot().ecs.total.component_gets == 1);
    a.stop();
    b.stop();
  }

  {
    profiling::Collector mine({.sample_process = false});
    CHECK(mine.start());
    EcsCounterTotals theirs;
    std::thread other([&] {
      EntityCollection local;
      for (int i = 0; i < 3; ++i)
        local.createEntity();
      profiling::Collector c({.sample_process = false});
      if (!c.start())
        return;
      local.merge_entity_arrays();
      (void)EntityQuery(local).gen();
      (void)EntityQuery(local).gen();
      c.end_frame(10);
      theirs = c.snapshot().ecs.total;
      c.stop();
    });
    other.join();
    mine.end_frame(10);
    CHECK(mine.snapshot().ecs.total == EcsCounterTotals{});
    CHECK(theirs.queries == 2);
    CHECK(theirs.query_results == 6);
    CHECK(theirs.merges == 1);
    CHECK(theirs.merged_temp_entities == 3);
    mine.stop();
  }

  std::printf("ecs_counters_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
