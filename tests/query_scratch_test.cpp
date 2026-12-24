
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/memory/query_arena.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <memory_resource>
#include <new>
#include <vector>

using namespace afterhours;

static std::atomic<bool> g_counting{false};
static std::atomic<size_t> g_big_allocs{0};
static constexpr size_t kBig = 256;

static void note_alloc(size_t n) {
  if (g_counting.load(std::memory_order_relaxed) && n >= kBig)
    g_big_allocs.fetch_add(1, std::memory_order_relaxed);
}

void *operator new(size_t n) {
  note_alloc(n);
  void *p = std::malloc(n ? n : 1);
  if (!p) throw std::bad_alloc();
  return p;
}
void *operator new(size_t n, const std::nothrow_t &) noexcept {
  note_alloc(n);
  return std::malloc(n ? n : 1);
}
void *operator new(size_t n, std::align_val_t a) {
  note_alloc(n);
  void *p = nullptr;
  if (posix_memalign(&p, static_cast<size_t>(a), n ? n : 1) != 0)
    throw std::bad_alloc();
  return p;
}
void *operator new(size_t n, std::align_val_t a,
                   const std::nothrow_t &) noexcept {
  note_alloc(n);
  void *p = nullptr;
  if (posix_memalign(&p, static_cast<size_t>(a), n ? n : 1) != 0)
    return nullptr;
  return p;
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }
void operator delete(void *p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void *p, size_t, std::align_val_t) noexcept {
  std::free(p);
}

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

struct Tag : BaseComponent {};
struct Score : BaseComponent { int value = 0; };

static std::vector<int> ids_of(const RefEntities &r) {
  std::vector<int> ids;
  for (const Entity &e : r) ids.push_back(e.id);
  return ids;
}

static size_t count_big_allocs = 0;
static void begin_count() {
  g_big_allocs.store(0, std::memory_order_relaxed);
  g_counting.store(true, std::memory_order_relaxed);
}
static void end_count() {
  g_counting.store(false, std::memory_order_relaxed);
  count_big_allocs = g_big_allocs.load(std::memory_order_relaxed);
}

int main() {
  constexpr int kCount = 200;
  constexpr int kIters = 8;

  EntityCollection ec;
  for (int i = 0; i < kCount; ++i) {
    Entity &e = ec.createEntity();
    e.addComponent<Tag>();
    e.addComponent<Score>().value = kCount - i;
  }
  ec.cleanup();

  {
    begin_count();
    for (int i = 0; i < kIters; ++i) {
      auto r = EntityQuery(ec).whereHasComponent<Tag>().gen();
      (void)r;
    }
    end_count();
  }
  printf("gen(): %zu big allocs over %d fresh queries\n", count_big_allocs,
         kIters);
  CHECK(count_big_allocs >= static_cast<size_t>(kIters));

  RefEntities scratch;
  {
    auto warm = EntityQuery(ec).whereHasComponent<Tag>().gen_into(scratch);
    CHECK(warm.size() == static_cast<size_t>(kCount));
  }
  {
    begin_count();
    for (int i = 0; i < kIters; ++i) {
      auto &r = EntityQuery(ec).whereHasComponent<Tag>().gen_into(scratch);
      (void)r;
    }
    end_count();
  }
  printf("gen_into(): %zu big allocs over %d fresh queries\n", count_big_allocs,
         kIters);
  CHECK(count_big_allocs == 0);

  auto fresh = EntityQuery(ec).whereHasComponent<Tag>().gen();
  CHECK(ids_of(fresh) == ids_of(scratch));
  CHECK(scratch.capacity() >= scratch.size());


  // Several results alive at once, sorted differently, freed together --
  // the case one scratch vector cannot cover. Zero big allocations: the
  // arena was paid for before counting started.
  {
    Arena frame(256 * 1024);
    begin_count();
    auto cooks = gen_arena(EntityQuery(ec).whereHasComponent<Tag>(), frame);
    auto again = gen_arena(EntityQuery(ec).whereHasComponent<Tag>(), frame);
    auto ordered = gen_arena(
        EntityQuery(ec).whereHasComponent<Tag>().orderByLambda([](const Entity &a, const Entity &b) {
          return a.get<Score>().value < b.get<Score>().value;
        }),
        frame);
    end_count();
    printf("gen_arena(): %zu big allocs for 3 live results, %zu arena bytes\n",
           count_big_allocs, frame.used());
    CHECK(count_big_allocs == 0);
    CHECK(cooks.size() == static_cast<size_t>(kCount));
    CHECK(again.size() == cooks.size() && ordered.size() == cooks.size());
    CHECK(cooks.data() != again.data());
    // Sorting one leaves the others in query order.
    std::sort(cooks.begin(), cooks.end(), [](const Entity &a, const Entity &b) {
      return a.id > b.id;
    });
    CHECK(cooks[0].get().id > cooks[1].get().id);
    CHECK(again[0].get().id < again[1].get().id);
    // orderBy ran inside the arena result, post-sort mods included.
    CHECK(ordered[0].get().get<Score>().value == 1);
    CHECK(ordered[ordered.size() - 1].get().get<Score>().value == kCount);
    const size_t peak = frame.used();
    frame.reset();
    CHECK(frame.used() == 0);
    auto next_frame = gen_arena(EntityQuery(ec).whereHasComponent<Tag>(), frame);
    CHECK(next_frame.size() == static_cast<size_t>(kCount));
    CHECK(frame.used() <= peak);
  }

  // std's spelling of the same trade, through the same gen_into.
  {
    std::array<std::byte, 64 * 1024> buffer;
    std::pmr::monotonic_buffer_resource pool(buffer.data(), buffer.size(),
                                             std::pmr::null_memory_resource());
    std::pmr::vector<RefEntity> results(&pool);
    begin_count();
    EntityQuery(ec).whereHasComponent<Tag>().gen_into(results);
    end_count();
    printf("pmr gen_into(): %zu big allocs\n", count_big_allocs);
    CHECK(count_big_allocs == 0);
    CHECK(results.size() == static_cast<size_t>(kCount));
    CHECK(ids_of(fresh).front() == results.front().get().id);
  }

  // A filtered-to-nothing arena result is empty, not a dangling guess.
  {
    Arena small(4096);
    auto none = gen_arena(
        EntityQuery(ec).whereHasComponent<Tag>().add_filter([](const Entity &) {
          return false;
        }),
        small);
    CHECK(none.empty());
  }


  // Post-sort filtering erases inside the arena container too.
  {
    Arena frame(64 * 1024);
    auto top = gen_arena(
        EntityQuery(ec)
            .whereHasComponent<Tag>()
            .orderByLambda([](const Entity &a, const Entity &b) {
              return a.get<Score>().value < b.get<Score>().value;
            })
            .add_filter(
                [](const Entity &e) { return e.get<Score>().value <= 5; }),
        frame);
    CHECK(top.size() == 5);
    CHECK(top[0].get().get<Score>().value == 1 &&
          top[4].get().get<Score>().value == 5);
  }

  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
