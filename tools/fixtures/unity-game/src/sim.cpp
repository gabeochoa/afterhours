#include "screens.h"

namespace game {
namespace sim {

using namespace afterhours;

struct Position : BaseComponent {
  float x = 0.f;
};

struct Velocity : BaseComponent {
  float dx = 0.f;
};

struct Move : System<Position, Velocity> {
  void for_each_with(Entity &, Position &p, Velocity &v, float dt) override {
    p.x += v.dx * dt;
  }
};

} // namespace sim

float run_sim() {
  using namespace afterhours;
  auto &ball = EntityHelper::createEntity();
  ball.addComponent<sim::Position>();
  ball.addComponent<sim::Velocity>().dx = 10.f;
  EntityHelper::merge_entity_arrays();

  SystemManager systems;
  systems.register_update_system(std::make_unique<sim::Move>());
  for (int frame = 0; frame < 60; frame++)
    systems.run(1.f / 60.f);
  return ball.get<sim::Position>().x;
}

} // namespace game
