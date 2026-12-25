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
  float wind = 0.f;
  float temperature_delta = 0.f;  // from base_temperature
  float precipitation = 0.f;      // 0..1
};

// Systems own every field except fronts.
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

// Games set shelter (0..1); the plugin writes the rest.
struct Exposed : afterhours::BaseComponent {
  float shelter = 0.f;
  float wetness = 0.f;
  float feels_like = 18.f;
};

}
