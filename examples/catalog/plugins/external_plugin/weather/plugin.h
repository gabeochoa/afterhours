#pragma once

// Copy this folder into a game; README.md covers the boundary.

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include <afterhours/src/ecs.h>
#include <afterhours/src/plugin.h>

#include "components.h"
#include "systems.h"

namespace weather {

struct WeatherPlugin {
  float base_temperature = 18.f;
  float transition_seconds = 5.f;
  bool loop = true;
  float starts_at = 0.f; // a save file hands this back to resume a sky
  std::vector<Front> fronts = {
      {.condition = Condition::Clear, .seconds = 120.f, .wind = 1.f},
      {.condition = Condition::Overcast,
       .seconds = 60.f,
       .wind = 3.f,
       .temperature_delta = -2.f},
      {.condition = Condition::Rain,
       .seconds = 60.f,
       .wind = 5.f,
       .temperature_delta = -4.f,
       .precipitation = 0.7f},
      {.condition = Condition::Clear, .seconds = 120.f, .wind = 2.f},
  };

  // Once per world: a second install ticks the sky twice a frame.
  void install(afterhours::PluginContext &ctx) const {
    std::vector<Front> schedule;
    for (const Front &front : fronts)
      if (front.seconds > 0.f)
        schedule.push_back(front);
    if (schedule.empty())
      schedule.push_back(Front{});

    Sky &sky = ctx.ensure_singleton<Sky>();
    sky.fronts = std::move(schedule);
    sky.base_temperature = base_temperature;
    sky.transition_seconds = std::max(transition_seconds, 0.f);
    sky.loop = loop;
    sky.elapsed = std::max(starts_at, 0.f);
    refresh(sky);

    ctx.add_system(afterhours::Stage::Update, std::make_unique<AdvanceSky>(),
                   "weather");
    // PostUpdate, so game Update systems see last frame's wetness.
    ctx.add_system(afterhours::Stage::PostUpdate,
                   std::make_unique<ApplyWeather>(ctx.collection), "weather");
  }
};

static_assert(afterhours::InstallablePlugin<WeatherPlugin>);

// nullptr where the plugin wasn't installed.
inline Sky *sky(afterhours::EntityCollection &world) {
  return world.get_singleton_cmp<Sky>();
}

} // namespace weather
