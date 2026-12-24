#pragma once

// The component vocabulary. Games add Exposed to whatever gets rained
// on and read Sky; they don't need to know how either one is updated.

#include <string_view>
#include <vector>

#include <afterhours/src/ecs.h>

namespace weather {

enum class Condition { Clear, Overcast, Rain, Storm };

inline std::string_view name(Condition condition) {
  switch (condition) {
  case Condition::Clear:
    return "clear";
  case Condition::Overcast:
    return "overcast";
  case Condition::Rain:
    return "rain";
  case Condition::Storm:
    return "storm";
  }
  return "clear";
}

// One stretch of the schedule. Fronts run in order and the schedule
// loops, so a game that wants a different Tuesday installs a different
// list or replaces Sky::fronts and calls restart().
struct Front {
  Condition condition = Condition::Clear;
  float seconds = 60.f;
  float wind = 0.f;               // signed; your units, your animation
  float temperature_delta = 0.f;  // from the plugin's base temperature
  float precipitation = 0.f;      // 0 dry, 1 a proper downpour
};

// The singleton. Read it, don't write it -- the systems own every
// field except fronts, and elapsed is the clock a save file needs.
struct Sky : afterhours::BaseComponent {
  std::vector<Front> fronts;
  float base_temperature = 18.f;
  float transition_seconds = 5.f;
  bool loop = true;

  float elapsed = 0.f;
  Condition condition = Condition::Clear;
  float wind = 0.f;
  float temperature = 18.f;
  float precipitation = 0.f;

  [[nodiscard]] bool raining() const { return precipitation > 0.05f; }

  // Start the schedule again from its first front. The next system
  // tick fills the readings back in.
  void restart() { elapsed = 0.f; }
};

// Add this to anything the weather should reach. Shelter is yours to
// set whenever cover changes; wetness is the plugin's answer, from 0
// dry to 1 soaked.
struct Exposed : afterhours::BaseComponent {
  float shelter = 0.f; // 0 outdoors, 1 fully under cover
  float wetness = 0.f;
  // How cold it feels to this entity: wind and wet clothes both bite,
  // and shelter blunts both.
  float feels_like = 18.f;
};

} // namespace weather
