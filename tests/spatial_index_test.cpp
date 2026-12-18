#ifndef AFTER_HOURS_USE_NONE
#define AFTER_HOURS_USE_NONE 1
#endif

#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_SYSTEM
#include <afterhours/ah.h>
#include <afterhours/src/plugins/spatial_index.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <vector>

using namespace afterhours;
using Index = spatial_index::Index<int>;
using Entry = Index::Entry;

static int checks = 0, failures = 0;
static void check(bool c, const char *e, int l) {
  checks++;
  if (!c) { failures++; std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, l); }
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

static std::vector<int> sorted(std::vector<int> v) {
  std::sort(v.begin(), v.end());
  return v;
}

static std::vector<int> brute_radius(const std::vector<Entry> &es, Vector2Type c, float r) {
  std::vector<int> out;
  for (auto &e : es)
    if (distance_sq(e.pos, c) <= r * r) out.push_back(e.id);
  return sorted(out);
}

static std::vector<int> brute_box(const std::vector<Entry> &es, Vector2Type mn, Vector2Type mx) {
  std::vector<int> out;
  for (auto &e : es)
    if (e.pos.x >= mn.x && e.pos.x <= mx.x && e.pos.y >= mn.y && e.pos.y <= mx.y)
      out.push_back(e.id);
  return sorted(out);
}

int main() {
  // No provider yet: the ECS query helpers return empty, not a crash.
  {
    CHECK(spatial_index::query_radius({0.f, 0.f}, 10.f).empty());
    CHECK(spatial_index::query_box({0.f, 0.f}, {10.f, 10.f}).empty());
  }
  // Empty index.
  {
    Index idx;
    CHECK(idx.empty());
    CHECK(idx.query_radius({0, 0}, 10).empty());
    CHECK(idx.query_box({0, 0}, {10, 10}).empty());
  }
  // Static + dynamic queried together; rebuild_dynamic replaces, not appends.
  {
    Index idx(10.f);
    idx.rebuild_static(std::vector<Entry>{{1, {0, 0}}, {2, {5, 0}}});
    idx.rebuild_dynamic(std::vector<Entry>{{3, {0, 5}}});
    CHECK(sorted(idx.query_radius({0, 0}, 5)) == std::vector<int>({1, 2, 3}));
    CHECK(sorted(idx.query_box({-1, -1}, {5, 0})) == std::vector<int>({1, 2}));
    idx.rebuild_dynamic(std::vector<Entry>{{4, {100, 100}}});
    CHECK(sorted(idx.query_radius({0, 0}, 5)) == std::vector<int>({1, 2}));
    CHECK(idx.size() == 3 && idx.static_size() == 2 && idx.dynamic_size() == 1);
    idx.clear_dynamic();
    CHECK(idx.size() == 2);
  }
  // Boundary: points exactly on radius / box edge / cell boundaries included.
  {
    Index idx(10.f);
    idx.rebuild(std::vector<Entry>{{1, {10, 0}}, {2, {20, 20}}, {3, {-10, -10}}, {4, {11, 0}}});
    CHECK(sorted(idx.query_radius({0, 0}, 10)) == std::vector<int>({1}));
    CHECK(sorted(idx.query_box({10, 0}, {20, 20})) == std::vector<int>({1, 2, 4}));
    CHECK(idx.query_radius({0, 0}, -1).empty());
    CHECK(idx.query_box({5, 5}, {0, 0}).empty());
  }
  // set_cell_size re-grids both layers from the retained entries:
  // results stay brute-force-equal across resizes, and invalid sizes
  // are ignored.
  {
    std::vector<Entry> statik{{1, {0, 0}}, {2, {37, -12}}, {3, {-64, 64}}};
    std::vector<Entry> dyn{{4, {5, 5}}, {5, {-5, 100}}};
    std::vector<Entry> all = statik;
    all.insert(all.end(), dyn.begin(), dyn.end());
    Index idx(10.f);
    idx.rebuild_static(statik);
    idx.rebuild_dynamic(dyn);
    for (float cell : {10.f, 1000.f, 1.f, 7.5f, 64.f}) {
      idx.set_cell_size(cell);
      CHECK(idx.cell_size() == cell);
      CHECK(sorted(idx.query_radius({0, 0}, 50)) == brute_radius(all, {0, 0}, 50));
      CHECK(sorted(idx.query_box({-70, -20}, {40, 70})) ==
            brute_box(all, {-70, -20}, {40, 70}));
      CHECK(idx.size() == 5);
    }
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (float bad : {0.f, -5.f, nan, inf}) {
      idx.set_cell_size(bad);
      CHECK(idx.cell_size() == 64.f);
      CHECK(sorted(idx.query_radius({0, 0}, 50)) == brute_radius(all, {0, 0}, 50));
    }
    idx.set_cell_size(64.f); // same size: no-op, still correct
    CHECK(sorted(idx.query_radius({0, 0}, 50)) == brute_radius(all, {0, 0}, 50));
    idx.clear();
    idx.set_cell_size(3.f); // resize on an empty index
    CHECK(idx.empty() && idx.cell_size() == 3.f);
  }
  // Huge queries and non-finite / huge coordinates: no UB, no walking
  // ~1e9 cells, results still brute-force-equal for finite entries.
  {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    Index idx(64.f);
    std::vector<Entry> es{{1, {0, 0}}, {2, {100, -50}}, {3, {-1000, 1000}}};
    idx.rebuild(es);
    CHECK(sorted(idx.query_radius({0, 0}, 1e6f)) == brute_radius(es, {0, 0}, 1e6f));
    CHECK(sorted(idx.query_radius({0, 0}, 1e6f)) == std::vector<int>({1, 2, 3}));
    CHECK(sorted(idx.query_box({-1e6f, -1e6f}, {1e6f, 1e6f})) ==
          brute_box(es, {-1e6f, -1e6f}, {1e6f, 1e6f}));
    CHECK(sorted(idx.query_radius({0, 0}, inf)) == std::vector<int>({1, 2, 3}));
    CHECK(sorted(idx.query_box({-inf, -inf}, {inf, inf})) ==
          std::vector<int>({1, 2, 3}));
    CHECK(idx.query_radius({0, 0}, nan).empty());
    CHECK(idx.query_radius({nan, 0}, 10).empty());
    CHECK(idx.query_radius({inf, 0}, 10).empty());
    CHECK(idx.query_box({nan, 0}, {10, 10}).empty());
    CHECK(idx.query_box({0, 0}, {10, nan}).empty());
    // Non-finite entries are not indexed.
    idx.rebuild(std::vector<Entry>{{1, {0, 0}}, {2, {nan, 0}}, {3, {inf, 0}}, {4, {0, -inf}}});
    CHECK(idx.size() == 1);
    CHECK(sorted(idx.query_radius({0, 0}, inf)) == std::vector<int>({1}));
    // Coordinates far past int32 cell range clamp safely and still
    // filter by exact position.
    idx.rebuild(std::vector<Entry>{{1, {1e12f, 0}}, {2, {-1e12f, 5}}, {3, {0, 0}}});
    CHECK(sorted(idx.query_radius({1e12f, 0}, 10)) == std::vector<int>({1}));
    CHECK(sorted(idx.query_radius({0, 0}, 10)) == std::vector<int>({3}));
    CHECK(sorted(idx.query_box({-1e12f, 0}, {-1e12f + 100.f, 10})) ==
          std::vector<int>({2}));
    CHECK(sorted(idx.query_radius({0, 0}, 2e12f)) == std::vector<int>({1, 2, 3}));
  }
  // Duplicate ids across layers return one result per matching entry.
  {
    Index idx(10.f);
    idx.rebuild_static(std::vector<Entry>{{7, {0, 0}}});
    idx.rebuild_dynamic(std::vector<Entry>{{7, {1, 1}}, {8, {2, 2}}});
    CHECK(sorted(idx.query_radius({0, 0}, 5)) == std::vector<int>({7, 7, 8}));
    CHECK(sorted(idx.query_box({-1, -1}, {5, 5})) == std::vector<int>({7, 7, 8}));
  }
  // Randomized: grid equals brute force over both layers.
  {
    std::mt19937 rng(223);
    std::uniform_real_distribution<float> p(-100.f, 100.f), q(-80.f, 80.f);
    std::uniform_real_distribution<float> rad(0.f, 60.f);
    for (float cell : {1.f, 7.5f, 32.f, 64.f}) {
      std::vector<Entry> statik, dyn, all;
      for (int i = 0; i < 200; i++) statik.push_back({i, {p(rng), p(rng)}});
      for (int i = 200; i < 400; i++) dyn.push_back({i, {p(rng), p(rng)}});
      all.insert(all.end(), statik.begin(), statik.end());
      all.insert(all.end(), dyn.begin(), dyn.end());
      Index idx(cell);
      idx.rebuild_static(statik);
      idx.rebuild_dynamic(dyn);
      for (int t = 0; t < 100; t++) {
        Vector2Type c{q(rng), q(rng)};
        float r = rad(rng);
        CHECK(sorted(idx.query_radius(c, r)) == brute_radius(all, c, r));
        Vector2Type mn{q(rng), q(rng)};
        Vector2Type mx{mn.x + rad(rng), mn.y + rad(rng)};
        CHECK(sorted(idx.query_box(mn, mx)) == brute_box(all, mn, mx));
      }
    }
  }
  // ECS surface: HasSpatialPosition entities are indexed by the plugin
  // system and queried by entity id, with moves picked up next update.
  {
    SystemManager sm;
    Entity &manager = EntityHelper::createEntity();
    spatial_index::add_singleton_components(manager);
    spatial_index::enforce_singletons(sm);
    spatial_index::register_update_systems(sm);

    Entity &wall = EntityHelper::createEntity();
    wall.addComponent<spatial_index::HasSpatialPosition>(Vector2Type{0.f, 0.f}, true);
    Entity &npc = EntityHelper::createEntity();
    npc.addComponent<spatial_index::HasSpatialPosition>(Vector2Type{3.f, 4.f});
    Entity &far = EntityHelper::createEntity();
    far.addComponent<spatial_index::HasSpatialPosition>(Vector2Type{100.f, 100.f});
    EntityHelper::merge_entity_arrays();
    const EntityID wall_id = wall.id, npc_id = npc.id, far_id = far.id;
    auto *provider = EntityHelper::get_singleton_cmp<spatial_index::ProvidesSpatialIndex>();
    CHECK(provider != nullptr);

    sm.run(1.f / 60.f);
    CHECK(sorted(spatial_index::query_radius({0.f, 0.f}, 5.f)) ==
          std::vector<EntityID>({wall_id, npc_id}));
    CHECK(sorted(spatial_index::query_box({-1.f, -1.f}, {1.f, 1.f})) ==
          std::vector<EntityID>({wall_id}));
    CHECK(provider->static_rebuilds == 1);

    // Unchanged static set: the static layer is not rebuilt again.
    sm.run(1.f / 60.f);
    CHECK(provider->static_rebuilds == 1);
    CHECK(sorted(spatial_index::query_radius({0.f, 0.f}, 5.f)) ==
          std::vector<EntityID>({wall_id, npc_id}));

    // A dynamic move rebuilds only the dynamic layer.
    npc.get<spatial_index::HasSpatialPosition>().pos = {100.f, 100.f};
    sm.run(1.f / 60.f);
    CHECK(provider->static_rebuilds == 1);
    CHECK(sorted(spatial_index::query_radius({0.f, 0.f}, 5.f)) ==
          std::vector<EntityID>({wall_id}));
    CHECK(sorted(spatial_index::query_radius({100.f, 100.f}, 1.f)) ==
          std::vector<EntityID>({npc_id, far_id}));

    // A static entity moving through the ECS path is picked up next
    // update (the static cache sees the (id, pos) change).
    wall.get<spatial_index::HasSpatialPosition>().pos = {50.f, 50.f};
    sm.run(1.f / 60.f);
    CHECK(provider->static_rebuilds == 2);
    CHECK(spatial_index::query_radius({0.f, 0.f}, 5.f).empty());
    CHECK(sorted(spatial_index::query_radius({50.f, 50.f}, 1.f)) ==
          std::vector<EntityID>({wall_id}));

    // Entity removal: the stale id leaves the index on the next update.
    npc.cleanup = true;
    EntityHelper::cleanup();
    sm.run(1.f / 60.f);
    CHECK(sorted(spatial_index::query_radius({100.f, 100.f}, 1.f)) ==
          std::vector<EntityID>({far_id}));

    // Component removal: same, without removing the entity.
    far.removeComponent<spatial_index::HasSpatialPosition>();
    sm.run(1.f / 60.f);
    CHECK(spatial_index::query_radius({100.f, 100.f}, 1.f).empty());

    // Static entity removal also invalidates the static cache.
    wall.cleanup = true;
    EntityHelper::cleanup();
    sm.run(1.f / 60.f);
    CHECK(provider->static_rebuilds == 3);
    CHECK(spatial_index::query_radius({50.f, 50.f}, 1.f).empty());
    CHECK(provider->index.empty());
  }
  std::printf("spatial_index_test: %d checks, %d failures\n", checks, failures);
  return failures ? 1 : 0;
}
