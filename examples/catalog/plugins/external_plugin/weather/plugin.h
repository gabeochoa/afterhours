#pragma once

// Weather for afterhours, written the way a plugin outside the
// library would be. This folder is the whole plugin: copy it into a
// game, rename the namespace, and it keeps working, because nothing
// here reaches past <afterhours/src/ecs.h> and
// <afterhours/src/plugin.h>.
//
//   PluginContext(systems, world).use(weather::WeatherPlugin{
//       .base_temperature = 12.f,
//       .fronts = {{.condition = weather::Condition::Clear, .seconds = 90},
//                  {.condition = weather::Condition::Rain, .seconds = 45,
//                   .wind = 6, .temperature_delta = -4,
//                   .precipitation = 0.8f}}});
//
// Then add weather::Exposed to whatever gets rained on and read
// weather::sky(world) wherever the game draws or decides something.
// README.md next door covers the boundary rules and versioning.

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

  // Install once per world, at startup, in the order systems should
  // run. A second install would add a second pair of systems and tick
  // the sky twice a frame -- ensure_singleton alone doesn't make an
  // install idempotent, which is easy to misread it as promising.
  void install(afterhours::PluginContext &ctx) const {
    // A front with no duration can't be sampled, and an empty
    // schedule shouldn't leave a game with no sky at all.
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
    const Reading now = sample(sky, sky.elapsed);
    sky.condition = now.condition;
    sky.wind = now.wind;
    sky.temperature = now.temperature;
    sky.precipitation = now.precipitation;

    ctx.add_system(afterhours::Stage::Update, std::make_unique<AdvanceSky>(),
                   "weather");
    // PostUpdate, so the sky has already moved and game systems in
    // Update still see last frame's wetness -- pick the stage by who
    // should read fresh values, and say so where you install.
    ctx.add_system(afterhours::Stage::PostUpdate,
                   std::make_unique<ApplyWeather>(ctx.collection), "weather");
  }
};

static_assert(afterhours::InstallablePlugin<WeatherPlugin>);

// The sky for a world, or nullptr where the plugin wasn't installed.
// Taking the collection keeps this honest in a game with several
// worlds, where "the" sky doesn't mean anything on its own.
inline Sky *sky(afterhours::EntityCollection &world) {
  return world.get_singleton_cmp<Sky>();
}

} // namespace weather
