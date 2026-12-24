// The weather plugin in examples/catalog/plugins/external_plugin,
// tested the way an outside author would test their own. It's here
// rather than only in the catalog sweep so a core change that bends a
// plugin written against the public boundary fails in this suite,
// instead of in somebody's game months after a submodule bump.
//
// Including the plugin's own header is also the compile check: this
// translation unit asks for nothing else from afterhours, so the
// plugin has to stand up on ecs.h and plugin.h alone.

#include <cmath>
#include <cstdio>

#include "../examples/catalog/plugins/external_plugin/weather/plugin.h"

using namespace afterhours;

namespace {

int checks = 0;
int failures = 0;
void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}
bool near(float a, float b) { return std::abs(a - b) < 0.001f; }

weather::WeatherPlugin rainy() {
  return {.base_temperature = 10.f,
          .transition_seconds = 10.f,
          .fronts = {{.condition = weather::Condition::Clear,
                      .seconds = 20.f,
                      .wind = 0.f},
                     {.condition = weather::Condition::Rain,
                      .seconds = 40.f,
                      .wind = 10.f,
                      .temperature_delta = -10.f,
                      .precipitation = 1.f}}};
}

void transitions_blend() {
  EntityCollection world;
  SystemManager systems;
  PluginContext(systems, world).use(rainy());
  const weather::Sky &sky = *weather::sky(world);

  // Halfway into the ten-second window at the start of the rain.
  const weather::Reading arriving = weather::sample(sky, 25.f);
  check(near(arriving.precipitation, 0.5f), "rain arrives gradually");
  check(near(arriving.temperature, 5.f), "temperature blends with it");
  check(near(arriving.wind, 5.f), "and so does wind");
  check(weather::sample(sky, 22.f).condition == weather::Condition::Clear &&
            weather::sample(sky, 28.f).condition == weather::Condition::Rain,
        "the named condition flips halfway through the window");
  check(near(weather::sample(sky, 40.f).precipitation, 1.f),
        "inside a front, the reading is that front");
  check(near(weather::sample(sky, 60.f + 15.f).temperature,
             weather::sample(sky, 15.f).temperature),
        "the schedule loops");
}

void shelter_and_drying() {
  EntityCollection world;
  SystemManager systems;
  EntityHelper::ScopedCollection binding(world);
  auto config = rainy();
  config.starts_at = 30.f; // already raining properly
  config.loop = false;
  PluginContext(systems, world).use(config);

  Entity &outdoors = world.createEntity();
  outdoors.addComponent<weather::Exposed>();
  Entity &covered = world.createEntity();
  covered.addComponent<weather::Exposed>().shelter = 1.f;
  Entity &awning = world.createEntity();
  awning.addComponent<weather::Exposed>().shelter = 0.5f;
  world.merge_entity_arrays();

  for (int i = 0; i < 4; i++)
    systems.run(1.f);
  check(outdoors.get<weather::Exposed>().wetness > 0.9f,
        "an unsheltered entity gets soaked");
  check(covered.get<weather::Exposed>().wetness == 0.f,
        "full cover stays dry");
  check(awning.get<weather::Exposed>().wetness > 0.f &&
            awning.get<weather::Exposed>().wetness <
                outdoors.get<weather::Exposed>().wetness,
        "partial cover helps in proportion");
  check(outdoors.get<weather::Exposed>().feels_like <
            covered.get<weather::Exposed>().feels_like,
        "wet and windy feels colder than dry and sheltered");

  // The schedule ends on rain, so give this world a dry sky to dry in.
  weather::sky(world)->fronts = {{.condition = weather::Condition::Clear,
                                  .seconds = 100.f}};
  weather::sky(world)->restart();
  const float soaked = outdoors.get<weather::Exposed>().wetness;
  for (int i = 0; i < 10; i++)
    systems.run(1.f);
  check(outdoors.get<weather::Exposed>().wetness < soaked &&
            outdoors.get<weather::Exposed>().wetness > 0.f,
        "drying takes longer than soaking");
}

void saves_groups_and_two_worlds() {
  EntityCollection a;
  EntityCollection b;
  SystemManager systems_a;
  SystemManager systems_b;
  auto resumed = rainy();
  resumed.starts_at = 25.f;
  PluginContext(systems_a, a).use(resumed);
  PluginContext(systems_b, b)
      .use(weather::WeatherPlugin{.base_temperature = 30.f,
                                   .fronts = {{.seconds = 100.f}}});

  check(near(weather::sky(a)->precipitation, 0.5f),
        "a resumed sky starts mid-transition, not at the front's edge");
  check(near(weather::sky(b)->temperature, 30.f) &&
            !weather::sky(b)->raining(),
        "the other world has its own sky");

  Entity &walker = a.createEntity();
  walker.addComponent<weather::Exposed>();
  a.merge_entity_arrays();
  systems_a.set_group_enabled("weather", false);
  {
    EntityHelper::ScopedCollection binding(a);
    for (int i = 0; i < 10; i++)
      systems_a.run(1.f);
  }
  check(near(weather::sky(a)->elapsed, 25.f) &&
            walker.get<weather::Exposed>().wetness == 0.f,
        "disabling the group pauses the sky and its effects");

  systems_a.set_group_enabled("weather", true);
  {
    EntityHelper::ScopedCollection binding(a);
    systems_a.run(1.f);
  }
  check(near(weather::sky(a)->elapsed, 26.f), "and enabling it resumes");
  check(near(weather::sky(b)->elapsed, 0.f),
        "running one world never ticks the other");
}

void empty_schedule_still_has_a_sky() {
  EntityCollection world;
  SystemManager systems;
  PluginContext(systems, world)
      .use(weather::WeatherPlugin{.fronts = {{.seconds = 0.f}}});
  check(weather::sky(world) != nullptr &&
            weather::sky(world)->condition == weather::Condition::Clear,
        "a schedule with nothing usable in it falls back to clear");
  EntityCollection bare;
  check(weather::sky(bare) == nullptr,
        "a world without the plugin says so instead of inventing a sky");
}

} // namespace

int main() {
  transitions_blend();
  shelter_and_drying();
  saves_groups_and_two_worlds();
  empty_schedule_still_has_a_sky();
  std::printf("external_plugin_example_test: %d/%d\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
