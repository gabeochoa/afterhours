#pragma once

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

struct Front {
  Condition condition = Condition::Clear;
  float seconds = 60.f;
  float wind = 0.f;               // signed; your units, your animation
  float temperature_delta = 0.f;  // from the plugin's base temperature
  float precipitation = 0.f;      // 0 dry, 1 a proper downpour
};

// The systems own every field except fronts; elapsed is the save clock.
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

  void restart() { elapsed = 0.f; }
};

// Games set shelter; wetness and feels_like are the plugin's answer.
struct Exposed : afterhours::BaseComponent {
  float shelter = 0.f; // 0 outdoors, 1 fully under cover
  float wetness = 0.f;
  float feels_like = 18.f;
};

} // namespace weather
