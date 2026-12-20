#include "screens.h"

namespace game {
namespace combat {

using namespace afterhours;

struct Health : BaseComponent {
  int points = 10;
};

struct Hit : System<Health> {
  void for_each_with(Entity &, Health &health, float) override {
    health.points -= 3;
  }
};

} // namespace combat

int run_combat() {
  using namespace afterhours;
  auto &fighter = EntityHelper::createEntity();
  fighter.addComponent<combat::Health>();
  EntityHelper::merge_entity_arrays();

  SystemManager systems;
  systems.register_update_system(std::make_unique<combat::Hit>());
  systems.run(1.f / 60.f);
  return fighter.get<combat::Health>().points;
}

} // namespace game
