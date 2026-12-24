#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/plugins/npc_queue.h>

#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)

int main() {
  npc_queue::Line line;
  line.front = {2, 0, 0};
  line.direction = {0, 0, 5}; // not normalized on purpose
  line.spacing = 0.8f;
  line.capacity = 3;

  CHECK(line.join(10) == 0 && line.join(11) == 1 && line.join(12) == 2);
  CHECK(line.join(11) == 1);          // asking again keeps the place
  CHECK(!line.join(13).has_value());  // full
  CHECK(std::fabs(line.slot_position(2).z - 1.6f) < 0.001f);
  CHECK(line.at_front() == 10);

  // The whole skeleton, simulated: walk to slots, serve the front, leave.
  std::map<EntityID, Vec3> pos{{10, {2, 0, 6}}, {11, {4, 0, 7}}, {12, {0, 0, 8}}};
  std::vector<EntityID> served;
  std::map<EntityID, int> announcements;
  for (int tick = 0; tick < 4000 && served.size() < 3; ++tick) {
    std::vector<EntityID> leaving;
    for (EntityID id : std::vector<EntityID>(line.members.begin(), line.members.end())) {
      const auto step = line.advance(id, pos[id]);
      if (step.just_reached_front) {
        announcements[id]++;
        served.push_back(id);
        leaving.push_back(id);
        continue;
      }
      Vec3 delta{step.target.x - pos[id].x, 0, step.target.z - pos[id].z};
      const float dist = std::sqrt(delta.x * delta.x + delta.z * delta.z);
      if (dist > 0.001f) {
        const float move = std::min(dist, 1.5f / 60.f);
        pos[id].x += delta.x / dist * move;
        pos[id].z += delta.z / dist * move;
      }
    }
    for (EntityID id : leaving) line.leave(id);
  }
  CHECK(served == std::vector<EntityID>({10, 11, 12}));
  CHECK(announcements[10] == 1 && announcements[11] == 1 &&
        announcements[12] == 1);
  CHECK(line.empty());

  // A middle leave shuffles targets up; a dead front cannot stall the line.
  line.capacity = 0;
  for (EntityID id : {1, 2, 3, 4}) line.join(id);
  CHECK(line.leave(2));
  CHECK(line.index_of(3) == 1);
  CHECK(std::fabs(line.advance(3, {2, 0, 0.8f}).target.z - 0.8f) < 0.001f);
  CHECK(line.prune([](EntityID id) { return id != 1; }) == 1);
  CHECK(line.at_front() == 3);
  const auto step = line.advance(3, {2, 0, 0});
  CHECK(step.just_reached_front && step.phase == npc_queue::Phase::AtFront);
  CHECK(!line.advance(3, {2, 0, 0}).just_reached_front);
  CHECK(line.advance(99, {}).phase == npc_queue::Phase::NotInLine);

  // Arriving matters: front of an empty line, still across the room.
  npc_queue::Line far;
  far.join(7);
  const auto walking = far.advance(7, {0, 0, 9});
  CHECK(walking.phase == npc_queue::Phase::Joining &&
        !walking.just_reached_front);

  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
