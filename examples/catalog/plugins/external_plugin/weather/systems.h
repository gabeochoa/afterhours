#pragma once

// The two systems, and the pure schedule math underneath them. The
// math is a free function on purpose: a game can ask what the sky will
// be doing in ten minutes without simulating ten minutes, and a test
// can pin a transition without standing up a world.

#include <algorithm>
#include <cmath>
#include <cstddef>

#include <afterhours/src/ecs.h>

#include "components.h"

namespace weather {

struct Reading {
  Condition condition = Condition::Clear;
  float wind = 0.f;
  float temperature = 18.f;
  float precipitation = 0.f;
};

// What the sky reads at `elapsed`. Fronts run back to back; the first
// transition_seconds of a front blend in from the one before it, so
// rain arrives instead of switching on. Numbers blend linearly and
// the named condition flips halfway. With loop off, the last front
// simply stays.
inline Reading sample(const Sky &sky, float elapsed) {
  if (sky.fronts.empty())
    return {.temperature = sky.base_temperature};

  float total = 0.f;
  for (const Front &front : sky.fronts)
    total += std::max(front.seconds, 0.f);
  if (total <= 0.f)
    return {.temperature = sky.base_temperature};

  float at = std::max(elapsed, 0.f);
  at = sky.loop ? std::fmod(at, total) : std::min(at, total);

  std::size_t index = sky.fronts.size() - 1;
  float into = sky.fronts.back().seconds;
  float start = 0.f;
  for (std::size_t i = 0; i < sky.fronts.size(); i++) {
    const float seconds = std::max(sky.fronts[i].seconds, 0.f);
    if (at < start + seconds || i + 1 == sky.fronts.size()) {
      index = i;
      into = at - start;
      break;
    }
    start += seconds;
  }

  const Front &current = sky.fronts[index];
  const float window = std::min(sky.transition_seconds, current.seconds);
  if (window <= 0.f || into >= window || (!sky.loop && index == 0))
    return {current.condition, current.wind,
            sky.base_temperature + current.temperature_delta,
            current.precipitation};

  const Front &previous =
      sky.fronts[(index + sky.fronts.size() - 1) % sky.fronts.size()];
  const float t = into / window;
  const auto blend = [t](float a, float b) { return a + (b - a) * t; };
  return {t < 0.5f ? previous.condition : current.condition,
          blend(previous.wind, current.wind),
          sky.base_temperature +
              blend(previous.temperature_delta, current.temperature_delta),
          blend(previous.precipitation, current.precipitation)};
}

struct AdvanceSky : afterhours::System<Sky> {
  void for_each_with(afterhours::Entity &, Sky &sky, float dt) override {
    sky.elapsed += dt;
    const Reading now = sample(sky, sky.elapsed);
    sky.condition = now.condition;
    sky.wind = now.wind;
    sky.temperature = now.temperature;
    sky.precipitation = now.precipitation;
  }
};

// Runs after AdvanceSky, so entities feel this frame's sky rather than
// last frame's. It keeps the collection it was installed into instead
// of asking the thread's default, which is what lets two worlds have
// different weather.
struct ApplyWeather : afterhours::System<Exposed> {
  afterhours::EntityCollection &world;
  const Sky *sky = nullptr;

  explicit ApplyWeather(afterhours::EntityCollection &world_)
      : world(world_) {}

  // Look the singleton up once per pass, not once per entity.
  void once(float) override { sky = world.get_singleton_cmp<Sky>(); }

  void for_each_with(afterhours::Entity &, Exposed &e, float dt) override {
    if (!sky)
      return;
    const float cover = std::clamp(e.shelter, 0.f, 1.f);
    const float rain = sky->precipitation * (1.f - cover);
    // Soaking is quicker than drying, and cover speeds the drying it
    // can't do outdoors in a storm.
    e.wetness = std::clamp(e.wetness + rain * dt * 0.25f -
                               (rain > 0.f ? 0.f : dt * 0.01f * (1.f + cover)),
                           0.f, 1.f);
    e.feels_like = sky->temperature -
                   (std::abs(sky->wind) * 0.4f + e.wetness * 6.f) *
                       (1.f - cover * 0.8f);
  }
};

} // namespace weather
