#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>

#include <cstdio>
#include <vector>

using namespace afterhours;

#if !AFTER_HOURS_RANDOM_ENABLED
#error "this test needs -DAFTER_HOURS_ENABLE_RANDOM; see the Makefile"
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

int main() {
  EntityCollection ec;
  for (int i = 0; i < 60; ++i)
    ec.createEntity().addComponent<Score>((i * 37) % 5);
  ec.cleanup();

  const auto picks = [&] {
    RandomEngine::get().set_seed(std::uint32_t{12345});
    std::vector<int> out;
    for (int i = 0; i < 16; ++i) {
      auto pick = EntityQuery(ec).whereHasComponent<Score>().gen_random();
      out.push_back(pick ? pick.asE().id : -1);
    }
    return out;
  };
  CHECK(picks() == picks());
  RandomEngine::get().set_seed(std::uint32_t{999});
  auto other = EntityQuery(ec).whereHasComponent<Score>().gen_random();
  CHECK(other.has_value());

  RNGStream a(std::uint32_t{7}), b(std::uint32_t{7});
  auto pa = EntityQuery(ec).whereHasComponent<Score>().gen_random(a);
  auto pb = EntityQuery(ec).whereHasComponent<Score>().gen_random(b);
  CHECK(pa.has_value() && pb.has_value() && pa.asE().id == pb.asE().id);

  EntityCollection bare;
  CHECK(!EntityQuery(bare).gen_random().has_value());

  const auto by_value = [](const Entity &l, const Entity &r) {
    return l.get<Score>().value < r.get<Score>().value;
  };
  std::vector<int> full, got;
  for (const Entity &e :
       EntityQuery(ec).whereHasComponent<Score>().orderByLambda(by_value).gen())
    full.push_back(e.id);
  for (const Entity &e : EntityQuery(ec)
                             .whereHasComponent<Score>()
                             .orderByLambda(by_value)
                             .take(7)
                             .gen())
    got.push_back(e.id);
  CHECK(got == std::vector<int>(full.begin(), full.begin() + 7));

  std::printf("query_random_enabled_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
