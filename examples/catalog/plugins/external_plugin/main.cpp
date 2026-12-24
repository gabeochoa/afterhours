// A host game for the weather plugin next door. This file is the
// part you'd write yourself: install the plugin into a world, put
// Exposed on the things weather reaches, and read the sky where the
// game makes a decision.
//
// The plugin lives in weather/ and includes nothing from this
// directory. Copying that folder into another game is the whole
// installation.

#include <cstdio>
#include <string>

#include "weather/plugin.h"

using namespace afterhours;

namespace {

struct Staff : BaseComponent {
  std::string name;
  float speed = 1.f;
};

// The game's own system, reading what the plugin produced. Wet staff
// move slower, which is a game rule and belongs here rather than in
// the plugin.
struct WetShoes : System<Staff, weather::Exposed> {
  void for_each_with(Entity &, Staff &staff, weather::Exposed &e,
                     float) override {
    staff.speed = 1.f - e.wetness * 0.4f;
  }
};

} // namespace

int main() {
  EntityCollection world;
  SystemManager systems;
  EntityHelper::ScopedCollection binding(world);

  PluginContext(systems, world)
      .use(weather::WeatherPlugin{
          .base_temperature = 12.f,
          .transition_seconds = 10.f,
          .fronts =
              {
                  {.condition = weather::Condition::Clear,
                   .seconds = 30.f,
                   .wind = 1.f},
                  {.condition = weather::Condition::Rain,
                   .seconds = 40.f,
                   .wind = 6.f,
                   .temperature_delta = -4.f,
                   .precipitation = 0.8f},
                  {.condition = weather::Condition::Clear,
                   .seconds = 60.f,
                   .wind = 2.f},
              },
      });
  systems.register_update_system(std::make_unique<WetShoes>());

  Entity &courier = world.createEntity();
  courier.addComponent<Staff>().name = "courier";
  courier.addComponent<weather::Exposed>();

  Entity &cook = world.createEntity();
  cook.addComponent<Staff>().name = "cook";
  cook.addComponent<weather::Exposed>().shelter = 1.f;
  world.merge_entity_arrays();

  // A forecast doesn't cost a simulation: sample() is pure.
  const weather::Reading later = weather::sample(*weather::sky(world), 50.f);
  std::printf("forecast for t=50s: %.*s, %.1fC\n",
              static_cast<int>(weather::name(later.condition).size()),
              weather::name(later.condition).data(), later.temperature);

  for (int second = 0; second <= 120; second += 20) {
    const weather::Sky &sky = *weather::sky(world);
    std::printf("t=%3ds  %-8.*s %5.1fC  courier %.0f%% wet at %.2fx, "
                "cook %.0f%% wet\n",
                second, static_cast<int>(weather::name(sky.condition).size()),
                weather::name(sky.condition).data(), sky.temperature,
                courier.get<weather::Exposed>().wetness * 100.f,
                courier.get<Staff>().speed,
                cook.get<weather::Exposed>().wetness * 100.f);
    for (int frame = 0; frame < 20; frame++)
      systems.run(1.f);
  }

  if (cook.get<weather::Exposed>().wetness != 0.f) {
    std::printf("FAIL: the cook was under cover the whole time\n");
    return 1;
  }
  if (later.condition != weather::Condition::Rain) {
    std::printf("FAIL: the forecast missed the rain\n");
    return 1;
  }
  // The courier got rained on and then had a dry spell to recover in.
  if (courier.get<Staff>().speed >= 1.f) {
    std::printf("FAIL: wet shoes should still be slowing the courier\n");
    return 1;
  }
  return 0;
}
