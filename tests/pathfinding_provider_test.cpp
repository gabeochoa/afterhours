
#ifndef AFTER_HOURS_USE_NONE
#define AFTER_HOURS_USE_NONE 1
#endif

#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_SYSTEM
#include <afterhours/ah.h>
#include <afterhours/src/plugins/pathfinding.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <thread>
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
  CHECK(bfs_path.front().x == start.x && bfs_path.front().y == start.y);
  CHECK(euclidean(bfs_path.back(), end) < 4.0f);
  for (size_t i = 1; i < bfs_path.size(); i++)
    CHECK(euclidean(bfs_path[i - 1], bfs_path[i]) == 1.0f);

  {
    pathfinding::init();
    pathfinding::register_walkability_checker(always_walkable);
    pathfinding::set_algorithm(pathfinding::Algorithm::BFS);
    Entity &actor = EntityHelper::createEntity();
    actor.addComponent<pathfinding::CanPathfind>();
    EntityHelper::merge_entity_arrays();
    bool completed = false;
    std::thread worker = pathfinding::start();
    pathfinding::request_path(
        actor.id, Vec2{0.f, 0.f}, Vec2{3.f, 3.f},
        [&completed, pad = std::array<char, 256>{}](
            const std::deque<Vec2> &) { completed = pad[0] == 0; });
    auto *provider = pathfinding::get_provider();
    for (int i = 0; i < 200 && provider->response_queue.empty(); i++)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    pathfinding::stop();
    worker.join();
    CHECK(!provider->response_queue.empty());
    pathfinding::PathfindingResponseSystem responses;
    responses.for_each_with(actor, *provider, 0.f);
    CHECK(completed);
    CHECK(actor.get<pathfinding::CanPathfind>().path_size > 0);

    static std::string logged;
    logged.clear();
    const auto previous_sink = log_sink_fn;
    log_sink_fn = [](const char *, const char *message) { logged += message; };
    provider->response_queue.push_back(pathfinding::PathResponse{
        .entity_id = 424242, .path = {}, .on_complete = {}});
    responses.for_each_with(actor, *provider, 0.f);
    log_sink_fn = previous_sink;
    CHECK(logged.find("Path requester 424242 no longer exists") !=
          std::string::npos);
  }

  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  if (tests_passed != tests_run) {
    printf("FAILURES: %d\n", tests_run - tests_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
