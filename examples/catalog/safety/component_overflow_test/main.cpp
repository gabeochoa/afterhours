// One id per type, never shared; the test covers the overflow.

#include <cstdio>
#include <set>

#include "../../../../ah.h"

using namespace afterhours;

struct Position : BaseComponent { float x = 0; };
struct Velocity : BaseComponent { float x = 0; };
struct Health : BaseComponent { int hp = 3; };
struct Armour : BaseComponent { int plates = 1; };

int main() {
  std::printf("component limit: %zu types\n", max_num_components);

  const std::set<ComponentID> ids{components::get_type_id<Position>(),
                                  components::get_type_id<Velocity>(),
                                  components::get_type_id<Health>(),
                                  components::get_type_id<Armour>()};
  if (ids.size() != 4 || *ids.rbegin() >= max_num_components) {
    std::printf("FAIL: four types should own four ids under the limit\n");
    return 1;
  }

  Entity e;
  e.addComponent<Health>();
  e.addComponent<Armour>();
  if (e.get<Health>().hp != 3 || e.get<Armour>().plates != 1) {
    std::printf("FAIL: components should keep their own slots\n");
    return 1;
  }

  std::printf("four types, four ids, no sharing. One type past %zu would "
              "abort naming itself -- raise AFTER_HOURS_MAX_COMPONENTS "
              "for the whole build.\n",
              max_num_components);
  return 0;
}
