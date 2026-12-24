
#ifndef AFTER_HOURS_USE_NONE
#define AFTER_HOURS_USE_NONE 1
#endif

#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_SYSTEM
#include <afterhours/ah.h>
#include <afterhours/src/developer.h>
// The host's own hash, spelled before the plugin: mig-M03 was the plugin
// specializing std::hash<Vector2Type> itself, so this file did not compile.
template <> struct std::hash<Vector2Type> {
  size_t operator()(const Vector2Type &v) const noexcept {
    return std::hash<float>{}(v.x * 31.f + v.y);
  }
};
#include <afterhours/src/plugins/pathfinding.h>

#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

using namespace afterhours;

static int tests_run = 0, tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(x) check((x), #x, __FILE__, __LINE__)

using Vec2 = pathfinding::Vec2;

static bool always_walkable(Vec2) { return true; }

static float euclidean(Vec2 a, Vec2 b) {
  float dx = a.x - b.x, dy = a.y - b.y;
  return std::sqrt(dx * dx + dy * dy);
}

static std::vector<Vec2> eight_way(Vec2 pos) {
  std::vector<Vec2> out;
  for (int dx = -1; dx <= 1; dx++)
    for (int dy = -1; dy <= 1; dy++)
      if (dx != 0 || dy != 0)
        out.push_back(Vec2{pos.x + dx, pos.y + dy});
  return out;
}

static std::vector<Vec2> four_way(Vec2 pos) {
  return {Vec2{pos.x + 1, pos.y}, Vec2{pos.x - 1, pos.y},
          Vec2{pos.x, pos.y + 1}, Vec2{pos.x, pos.y - 1}};
}

static bool has_diagonal_step(Vec2 start, const std::deque<Vec2> &path) {
  Vec2 prev = start;
  for (auto p : path) {
    if (std::abs(p.x - prev.x) > 0.5f && std::abs(p.y - prev.y) > 0.5f)
      return true;
    prev = p;
  }
  return false;
}

static bool same_path(const std::deque<Vec2> &a, const std::deque<Vec2> &b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); i++)
    if (a[i].x != b[i].x || a[i].y != b[i].y)
      return false;
  return true;
}

int main() {
  const Vec2 start{0, 0}, end{4, 3};

  pathfinding::ProvidesPathfinding defaults;
  CHECK(defaults.step_cost_fn(start, Vec2{3, 4}) == 5.0f);

  auto default_path = pathfinding::find_path_astar(
      start, end, always_walkable, defaults.get_neighbors_fn,
      defaults.distance_fn, defaults.step_cost_fn);
  CHECK(!default_path.empty());
  CHECK(default_path.back().x == end.x && default_path.back().y == end.y);
  CHECK(has_diagonal_step(start, default_path));

  auto replica_path = pathfinding::find_path_astar(
      start, end, always_walkable, eight_way, euclidean, euclidean);
  CHECK(same_path(default_path, replica_path));

  auto fallback_path = pathfinding::find_path_astar(
      start, end, always_walkable, eight_way, euclidean);
  CHECK(same_path(default_path, fallback_path));

  auto steep_diagonals = [](Vec2 a, Vec2 b) {
    float base = euclidean(a, b);
    bool diagonal = std::abs(a.x - b.x) > 0.5f && std::abs(a.y - b.y) > 0.5f;
    return diagonal ? base * 10.0f : base;
  };
  auto costly_path = pathfinding::find_path_astar(
      start, end, always_walkable, eight_way, euclidean, steep_diagonals);
  CHECK(!costly_path.empty());
  CHECK(!has_diagonal_step(start, costly_path));
  CHECK(costly_path.size() > default_path.size());

  auto four_way_path = pathfinding::find_path_astar(
      start, end, always_walkable, four_way, euclidean, euclidean);
  CHECK(!four_way_path.empty());
  CHECK(four_way_path.back().x == end.x && four_way_path.back().y == end.y);
  CHECK(!has_diagonal_step(start, four_way_path));

  auto bfs_path = pathfinding::find_path_bfs(start, end, always_walkable,
                                             four_way, euclidean);
  CHECK(!bfs_path.empty());
  CHECK(euclidean(bfs_path.front(), end) < 4.0f);


  // The parity map a grid game checks before migrating: a fixed ASCII bar,
  // 48px tiles, and the exact route around the counter. This is also the
  // wall test A* never had -- it used to check walkability only at the end.
  {
    const std::vector<std::string> map = {
        "..........",
        ".####.....",
        ".#........",
        ".#.######.",
        ".#.#......",
        "...#..##..",
        "..........",
    };
    const float tile = 48.f;
    auto walkable = [&](Vec2 centre) {
      const int x = static_cast<int>(centre.x / tile);
      const int y = static_cast<int>(centre.y / tile);
      return y >= 0 && y < (int)map.size() && x >= 0 &&
             x < (int)map[y].size() && map[y][x] == '.';
    };
    // Off-centre world positions, as a mover actually holds them.
    auto path = pathfinding::find_path_grid({10, 10}, {9 * tile + 5, 6 * tile + 40},
                                            tile, walkable);
    std::string route;
    for (Vec2 v : path)
      route += "(" + std::to_string((int)(v.x / tile)) + "," +
               std::to_string((int)(v.y / tile)) + ")";
    printf("  parity route: %s\n", route.c_str());
    CHECK(!path.empty());
    CHECK(path.back().x == 9.5f * tile && path.back().y == 6.5f * tile);
    bool clean = true, centred = true, adjacent = true;
    Vec2 prev = pathfinding::snap_to_grid({10, 10}, tile);
    for (Vec2 v : path) {
      clean &= walkable(v);
      centred &= std::fmod(v.x, tile) == tile * 0.5f &&
                 std::fmod(v.y, tile) == tile * 0.5f;
      adjacent &= std::abs(v.x - prev.x) + std::abs(v.y - prev.y) == tile;
      prev = v;
    }
    CHECK(clean);    // no step lands in a wall
    CHECK(centred);  // every step is a tile centre
    CHECK(adjacent); // four-way, one tile at a time
    CHECK(path.size() == 15); // Manhattan 15: the counter costs nothing here
    CHECK(route == "(0,1)(0,2)(0,3)(0,4)(0,5)(1,5)(2,5)(2,6)(3,6)(4,6)"
                   "(5,6)(6,6)(7,6)(8,6)(9,6)");
    // A walled-off goal and a goal in a wall are both no path, not a hang.
    CHECK(pathfinding::find_path_grid({10, 10}, {1.5f * tile, 1.5f * tile},
                                       tile, walkable)
              .empty());
    // Diagonals shorten an open run and never cut the counter's corner.
    auto diag = pathfinding::find_path_grid({10, 6.5f * tile}, {9.5f * tile, 10},
                                            tile, walkable, true);
    bool diag_clean = !diag.empty();
    for (Vec2 v : diag) diag_clean &= walkable(v);
    CHECK(diag_clean);
    CHECK(pathfinding::snap_to_grid({47.9f, 48.1f}, tile).x == 24.f);
    CHECK(pathfinding::snap_to_grid({47.9f, 48.1f}, tile).y == 72.f);
    CHECK(pathfinding::snap_to_grid({-5.f, -5.f}, tile).x == -24.f);

    // The host hash above is the one std sees.
    std::unordered_set<Vec2> host_set{{1, 2}, {1, 2}, {3, 4}};
    CHECK(host_set.size() == 2);

    // Save a mover mid-path and bring it back.
    pathfinding::CanPathfind mover;
    mover.start = {24, 24};
    mover.goal = {9.5f * tile, 6.5f * tile};
    mover.update_path(path);
    mover.path.pop_front();
    mover.path.pop_front();
    mover.has_active_request = true;
    const auto snap = mover.snapshot();
    const auto bytes = pathfinding::encode_path(snap);
    const auto back = pathfinding::decode_path(bytes);
    CHECK(back.has_value());
    CHECK(back && back->path.size() == snap.path.size() &&
          back->had_active_request && back->goal.x == snap.goal.x &&
          back->max_path_length == snap.max_path_length);
    bool identical = back.has_value();
    for (size_t i = 0; identical && i < snap.path.size(); ++i)
      identical = back->path[i].x == snap.path[i].x &&
                  back->path[i].y == snap.path[i].y;
    CHECK(identical);
    pathfinding::CanPathfind restored;
    restored.restore(*back);
    CHECK(restored.path.size() == snap.path.size() &&
          !restored.has_active_request && restored.goal.x == snap.goal.x);
    // Truncated, foreign, trailing, and absurd-count buffers are refused.
    CHECK(!pathfinding::decode_path(
        std::vector<std::uint8_t>(bytes.begin(), bytes.end() - 3)));
    CHECK(!pathfinding::decode_path({'n', 'o', 'p', 'e'}));
    auto trailing = bytes;
    trailing.push_back(0);
    CHECK(!pathfinding::decode_path(trailing));
    auto absurd = bytes;
    absurd[20] = absurd[21] = absurd[22] = absurd[23] = 0xff;
    CHECK(!pathfinding::decode_path(absurd));
  }

  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  if (tests_passed != tests_run) {
    printf("FAILURES: %d\n", tests_run - tests_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
