// Component ids and the limit behind them.
//
// Every component type gets one id, minted the first time any thread
// touches the type, and ids are never reused or shared. A build holds
// AFTER_HOURS_MAX_COMPONENTS ids in total (256 unless you raise the
// define). Asking for one type too many ends the process with a
// message naming the type and the limit, because every id it could
// return instead already belongs to a live type -- the old code handed
// back max-1, and two components quietly shared a slot.
//
// This example stays under the limit so it can run in the catalog
// sweep. tests/component_id_overflow_test.cpp covers the overflow
// itself, in a child process built with the limit turned down to 16.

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
