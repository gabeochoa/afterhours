#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/proximity_pool.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static bool at(const Vector3Type &p, float x, float y, float z) {
  return p.x == x && p.y == y && p.z == z;
}

struct Counters {
  int acquires = 0, releases = 0, factory_calls = 0, moves = 0;
  std::vector<Vector3Type> acquire_positions;
  std::vector<size_t> acquire_indices;
  std::vector<Vector3Type> move_from, move_to;
  std::vector<size_t> move_indices;

  void reset() {
    acquires = releases = factory_calls = moves = 0;
    acquire_positions.clear();
    acquire_indices.clear();
    move_from.clear();
    move_to.clear();
    move_indices.clear();
  }
};

static void wire(ProximityPool &pool, Counters &c) {
  pool.set_on_acquire([&](Entity &, const Vector3Type &pos, size_t i) {
    ++c.acquires;
    c.acquire_positions.push_back(pos);
    c.acquire_indices.push_back(i);
  });
  pool.set_on_release([&](Entity &) { ++c.releases; });
}

static void wire_move(ProximityPool &pool, Counters &c) {
  pool.set_on_move([&](Entity &, const Vector3Type &from,
                       const Vector3Type &to, size_t i) {
    ++c.moves;
    c.move_from.push_back(from);
    c.move_to.push_back(to);
    c.move_indices.push_back(i);
  });
}

static int slot_at(ProximityPool &pool, float x) {
  for (size_t s = 0; s < pool.size(); ++s) {
    auto p = pool.position_at(s);
    if (p && at(*p, x, 0.f, 0.f))
      return static_cast<int>(s);
  }
  return -1;
}

int main() {
  {
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 2, [&](Entity &) { ++c.factory_calls; });
    wire(pool, c);
    check(c.factory_calls == 2, "factory runs once per pool slot");
    check(pool.size() == 2 && pool.active_count() == 0, "starts all free");
    check(!pool.position_at(0).has_value(), "free slot has no position");

    std::vector<Vector3Type> desired = {{100.f, 0.f, 0.f},
                                        {30.f, 0.f, 0.f},
                                        {2.f, 0.f, 0.f},
                                        {1.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(pool.active_count() == 2, "two nearest cover the pool");
    check(c.acquires == 2 && c.releases == 0, "two acquires, no releases");
    bool got1 = false, got2 = false;
    for (auto &p : c.acquire_positions) {
      if (at(p, 1.f, 0.f, 0.f))
        got1 = true;
      if (at(p, 2.f, 0.f, 0.f))
        got2 = true;
    }
    check(got1 && got2, "acquires carry the two nearest positions");
    check(c.acquire_indices.size() == 2, "indices ride along");
  }
  {
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 3);
    wire(pool, c);
    std::vector<Vector3Type> desired = {{5.f, 0.f, 0.f},
                                        {8.f, 0.f, 0.f},
                                        {12.f, 0.f, 0.f},
                                        {40.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(pool.active_count() == 3, "three nearest active");
    OptEntity e5;
    for (size_t s = 0; s < pool.size(); ++s) {
      auto p = pool.position_at(s);
      if (p && at(*p, 5.f, 0.f, 0.f))
        e5 = pool.entity_at(s);
    }
    check(e5.valid(), "entity on the nearest position exists");
    c.reset();
    pool.update({1.f, 0.f, 0.f}, desired);
    check(c.acquires == 0 && c.releases == 0,
          "unchanged nearest set churns nothing");
    bool kept = false;
    for (size_t s = 0; s < pool.size(); ++s) {
      auto p = pool.position_at(s);
      if (p && at(*p, 5.f, 0.f, 0.f) &&
          pool.entity_at(s).value() == e5.value())
        kept = true;
    }
    check(kept, "nearest position keeps its entity");
  }
  {
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 2);
    wire(pool, c);
    std::vector<Vector3Type> desired = {{1.f, 0.f, 0.f},
                                        {2.f, 0.f, 0.f},
                                        {100.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(pool.active_count() == 2, "two active over three desired");
    OptEntity e1, e2;
    for (size_t s = 0; s < pool.size(); ++s) {
      auto p = pool.position_at(s);
      if (p && at(*p, 1.f, 0.f, 0.f))
        e1 = pool.entity_at(s);
      if (p && at(*p, 2.f, 0.f, 0.f))
        e2 = pool.entity_at(s);
    }
    check(e1.valid() && e2.valid(), "both near slots captured");
    c.reset();

    pool.update({100.f, 0.f, 0.f}, desired);
    check(c.releases == 1 && c.acquires == 1,
          "one recycle: one release, one acquire");
    bool still_kept = false, new_near = false, far_recycled = false;
    for (size_t s = 0; s < pool.size(); ++s) {
      auto p = pool.position_at(s);
      if (!p)
        continue;
      if (at(*p, 100.f, 0.f, 0.f)) {
        new_near = true;
        if (pool.entity_at(s).value() == e1.value())
          far_recycled = true;
      }
      if (at(*p, 2.f, 0.f, 0.f) && pool.entity_at(s).value() == e2.value())
        still_kept = true;
    }
    check(still_kept, "still-nearest position keeps its entity");
    check(new_near, "teleported player gets coverage at the new spot");
    check(far_recycled, "recycled entity came from the farthest slot");
  }
  {
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 4);
    wire(pool, c);
    std::vector<Vector3Type> desired = {{1.f, 0.f, 0.f},
                                        {3.f, 0.f, 0.f},
                                        {6.f, 0.f, 0.f},
                                        {9.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(pool.active_count() == 4, "all four covered");
    c.reset();

    desired.resize(1);
    pool.update({0.f, 0.f, 0.f}, desired);
    check(pool.active_count() == 1, "demand drop shrinks to one");
    check(c.releases == 3 && c.acquires == 0, "three releases, no acquires");
    bool only_nearest = false;
    for (size_t s = 0; s < pool.size(); ++s) {
      auto q = pool.position_at(s);
      if (q && at(*q, 1.f, 0.f, 0.f))
        only_nearest = true;
    }
    check(only_nearest && !pool.position_at(1).has_value(),
          "sole survivor sits on the nearest position");
    c.reset();

    std::vector<Vector3Type> none;
    pool.update({0.f, 0.f, 0.f}, none);
    check(pool.active_count() == 0 && c.releases == 1,
          "empty demand releases the last slot");
    check(!pool.entity_at(99).valid() && !pool.position_at(99).has_value(),
          "out-of-range slots read empty");
  }
  {
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 3);
    wire(pool, c);
    std::vector<Vector3Type> desired;
    for (int i = 0; i < 10; ++i)
      desired.push_back({static_cast<float>(i), 0.f, 0.f});
    pool.update({0.f, 0.f, 0.f}, desired);
    check(pool.active_count() == 3 && c.acquires == 3,
          "capacity caps the active set");
    bool ok = true;
    for (size_t s = 0; s < pool.size(); ++s) {
      auto p = pool.position_at(s);
      if (!p || !(p->x < 3.f))
        ok = false;
    }
    check(ok, "only the three nearest positions are covered");
  }

  {
    // A moved desired[i] refreshes its slot and fires on_move, not a
    // release/acquire pair.
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 2);
    wire(pool, c);
    wire_move(pool, c);
    std::vector<Vector3Type> desired = {{1.f, 0.f, 0.f},
                                        {2.f, 0.f, 0.f},
                                        {100.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    const int s1 = slot_at(pool, 1.f);
    check(s1 >= 0, "slot on the first position exists");
    Entity *e1 = pool.entity_at(static_cast<size_t>(s1)).value();
    c.reset();

    desired[0] = {1.5f, 0.f, 0.f};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(c.moves == 1 && c.acquires == 0 && c.releases == 0,
          "moved same index fires one move, no acquire/release");
    check(c.move_from.size() == 1 && at(c.move_from[0], 1.f, 0.f, 0.f) &&
              at(c.move_to[0], 1.5f, 0.f, 0.f) && c.move_indices[0] == 0,
          "move carries from, to, and index");
    auto moved = pool.position_at(static_cast<size_t>(s1));
    check(moved && at(*moved, 1.5f, 0.f, 0.f),
          "position_at follows the moved desired entry");
    check(pool.entity_at(static_cast<size_t>(s1)).value() == e1 &&
              pool.desired_at(static_cast<size_t>(s1)) == 0,
          "moved slot keeps its entity and index");
    c.reset();

    desired[0] = {50.f, 0.f, 0.f};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(c.moves == 1 && at(c.move_from[0], 1.5f, 0.f, 0.f),
          "second move starts from the refreshed position");
  }
  {
    // Without on_move, a moved desired[i] refires on_acquire at the new
    // position so acquire-only consumers still reposition.
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 2);
    wire(pool, c);
    std::vector<Vector3Type> desired = {{1.f, 0.f, 0.f},
                                        {2.f, 0.f, 0.f},
                                        {100.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    c.reset();

    desired[1] = {3.f, 0.f, 0.f};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(c.acquires == 1 && c.releases == 0,
          "moved same index refires acquire when no on_move is set");
    check(c.acquire_positions.size() == 1 &&
              at(c.acquire_positions[0], 3.f, 0.f, 0.f) &&
              c.acquire_indices[0] == 1,
          "refired acquire carries the new position and index");
    check(slot_at(pool, 3.f) >= 0 && slot_at(pool, 2.f) < 0,
          "slot sits at the new position, not the stale one");
  }
  {
    // Reordering desired onto identical positions keeps every slot: no
    // callbacks, same entities, indices updated to the new order.
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 2);
    wire(pool, c);
    wire_move(pool, c);
    std::vector<Vector3Type> desired = {{5.f, 0.f, 0.f},
                                        {8.f, 0.f, 0.f},
                                        {40.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    Entity *e5 =
        pool.entity_at(static_cast<size_t>(slot_at(pool, 5.f))).value();
    Entity *e8 =
        pool.entity_at(static_cast<size_t>(slot_at(pool, 8.f))).value();
    c.reset();

    desired = {{8.f, 0.f, 0.f}, {5.f, 0.f, 0.f}, {40.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(c.acquires == 0 && c.releases == 0 && c.moves == 0,
          "reordered same positions churn nothing");
    const int now5 = slot_at(pool, 5.f), now8 = slot_at(pool, 8.f);
    check(now5 >= 0 && now8 >= 0 && pool.active_count() == 2,
          "both positions stay covered after reorder");
    check(pool.entity_at(static_cast<size_t>(now5)).value() == e5 &&
              pool.desired_at(static_cast<size_t>(now5)) == 1,
          "entity at 5 keeps its seat under its new index");
    check(pool.entity_at(static_cast<size_t>(now8)).value() == e8 &&
              pool.desired_at(static_cast<size_t>(now8)) == 0,
          "entity at 8 keeps its seat under its new index");
    c.reset();

    desired[1] = {6.f, 0.f, 0.f};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(c.moves == 1 && c.move_indices[0] == 1 &&
              slot_at(pool, 6.f) == now5,
          "after reorder the slot follows its new index");
  }
  {
    // Re-init releases active slots and marks the old entities cleanup
    // instead of orphaning them.
    EntityCollection col;
    Counters c;
    ProximityPool pool(col, 2, [&](Entity &) { ++c.factory_calls; });
    wire(pool, c);
    std::vector<Vector3Type> desired = {{1.f, 0.f, 0.f},
                                        {2.f, 0.f, 0.f},
                                        {100.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    Entity *old0 = pool.entity_at(0).value();
    Entity *old1 = pool.entity_at(1).value();
    const int old_id0 = old0->id, old_id1 = old1->id;
    check(!old0->cleanup && !old1->cleanup, "pool entities start live");
    c.reset();

    pool.init(col, 1, [&](Entity &) { ++c.factory_calls; });
    check(c.releases == 2 && c.acquires == 0 && c.factory_calls == 1,
          "re-init releases the active slots and builds the new pool");
    check(pool.size() == 1 && pool.active_count() == 0,
          "re-init starts the new pool free");
    check(old0->cleanup && old1->cleanup,
          "re-init marks the old entities cleanup");
    check(pool.entity_at(0).valid() &&
              pool.entity_at(0).value() != old0 &&
              pool.entity_at(0).value() != old1,
          "new pool entity is fresh");

    col.cleanup();
    bool old_gone = true;
    size_t live = 0;
    for (const auto &sp : col.get_entities()) {
      if (!sp)
        continue;
      ++live;
      if (sp->id == old_id0 || sp->id == old_id1)
        old_gone = false;
    }
    check(old_gone && live == 1, "collection sweep removes the old entities");

    desired = {{7.f, 0.f, 0.f}};
    pool.update({0.f, 0.f, 0.f}, desired);
    check(c.acquires == 1 && slot_at(pool, 7.f) == 0,
          "pool works after re-init and sweep");
  }
  {
    // shutdown() releases, cleans up, is idempotent, and the destructor
    // does the same for a pool that was never shut down.
    EntityCollection col;
    Counters c;
    Entity *after_reinit = nullptr;
    {
      ProximityPool pool(col, 2);
      wire(pool, c);
      std::vector<Vector3Type> desired = {{1.f, 0.f, 0.f},
                                          {2.f, 0.f, 0.f},
                                          {100.f, 0.f, 0.f}};
      pool.update({0.f, 0.f, 0.f}, desired);
      Entity *old0 = pool.entity_at(0).value();
      Entity *old1 = pool.entity_at(1).value();
      c.reset();

      pool.shutdown();
      check(c.releases == 2 && pool.size() == 0 && pool.active_count() == 0,
            "shutdown releases the active slots and empties the pool");
      check(old0->cleanup && old1->cleanup,
            "shutdown marks pool entities cleanup");
      check(!pool.entity_at(0).valid() && !pool.position_at(0).has_value(),
            "shut-down pool reads empty");
      pool.shutdown();
      check(c.releases == 2, "second shutdown releases nothing");
      pool.update({0.f, 0.f, 0.f}, desired);
      check(c.acquires == 0, "update after shutdown acquires nothing");

      pool.init(col, 1);
      desired = {{9.f, 0.f, 0.f}};
      pool.update({0.f, 0.f, 0.f}, desired);
      check(pool.active_count() == 1 && slot_at(pool, 9.f) == 0,
            "init after shutdown revives the pool");
      after_reinit = pool.entity_at(0).value();
      c.reset();
    }
    check(c.releases == 1, "destructor releases the active slot");
    check(after_reinit && after_reinit->cleanup,
          "destructor marks pool entities cleanup");
  }
  {
    // Moving a pool transfers ownership: the moved-from pool releases and
    // cleans nothing.
    EntityCollection col;
    Counters c;
    std::vector<Vector3Type> desired = {{1.f, 0.f, 0.f}, {2.f, 0.f, 0.f}};
    Entity *kept = nullptr;
    {
      ProximityPool pool(col, 2);
      wire(pool, c);
      pool.update({0.f, 0.f, 0.f}, desired);
      kept = pool.entity_at(0).value();
      ProximityPool moved(std::move(pool));
      check(pool.size() == 0 && moved.size() == 2 &&
                moved.active_count() == 2,
            "move transfers the slots");
      c.reset();
      moved.shutdown();
      check(c.releases == 2 && kept->cleanup,
            "moved-to pool owns the release and cleanup");
    }
    check(c.releases == 2, "moved-from pool releases nothing on destruction");
  }

  std::printf("proximity_pool_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures > 0 ? 1 : 0;
}
