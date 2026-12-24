// With profiling compiled out the ECS counters don't exist: the collector
// is still one byte, it won't start, and doing real ECS work leaves the
// snapshot at zero. The disassembly check in the PR body is what proves the
// note calls themselves are gone rather than merely quiet.

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/profiling.h>

#include <cstdio>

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
};

int main() {
  static_assert(!profiling::available);
  static_assert(sizeof(profiling::Collector) == 1);

  EntityCollection ec;
  for (int i = 0; i < 10; ++i)
    ec.createEntity().addComponent<Pos>();
  ec.merge_entity_arrays();

  profiling::Collector collector;
  CHECK(!collector.start());
  CHECK(EntityQuery(ec).whereHasComponent<Pos>().gen().size() == 10);
  CHECK(ec.get_entities()[0]->has<Pos>());
  (void)ec.get_entities()[0]->get<Pos>();
  collector.end_frame(10);

  const auto snapshot = collector.snapshot();
  CHECK(snapshot.ecs.total == EcsCounterTotals{});
  CHECK(snapshot.ecs.last_frame == EcsCounterTotals{});
  CHECK(snapshot.ecs.components.empty());

  std::printf("ecs_counters_disabled_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
