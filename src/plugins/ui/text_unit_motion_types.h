#pragma once

// What a widget can ask for when its text arrives a unit at a time, and
// the state that request leaves behind. No tracks: ComponentConfig holds
// one optional TextUnitMotion, and describing a stagger should not cost
// springs, timelines, the track store, and profiling. The functions that
// drive tracks live in text_unit_motion.h.

#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../../core/base_component.h"
#include "text_units.h"

namespace afterhours {
namespace ui {

enum struct StaggerOrder { Forward, Reverse, CenterOut, Random };

struct TextUnitMotion {
  TextUnit unit = TextUnit::Char;
  float from_x = 0.f;
  float from_y = 8.f;
  float from_opacity = 0.f;
  float from_scale = 1.f;
  float duration = 0.35f;
  float stagger = 0.04f;
  StaggerOrder order = StaggerOrder::Forward;
};

inline float stagger_delay(size_t index, size_t count, float step, StaggerOrder order,
                           size_t seed = 0) {
  if (count == 0)
    return 0.f;
  size_t rank = index;
  switch (order) {
  case StaggerOrder::Forward:
    break;
  case StaggerOrder::Reverse:
    rank = count - 1 - index;
    break;
  case StaggerOrder::CenterOut: {
    const float centre = (static_cast<float>(count) - 1.f) / 2.f;
    rank = static_cast<size_t>(std::lround(std::fabs(static_cast<float>(index) - centre)));
    break;
  }
  case StaggerOrder::Random: {
    size_t state = seed * 0x9e3779b97f4a7c15ULL + count * 131u + 0x2545F4914F6CDD1DULL;
    const auto next = [&state] {
      state += 0x9e3779b97f4a7c15ULL;
      size_t h = state;
      h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
      h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
      return h ^ (h >> 31);
    };
    std::vector<size_t> order(count);
    for (size_t i = 0; i < count; ++i)
      order[i] = i;
    for (size_t i = count - 1; i > 0; --i)
      std::swap(order[i], order[next() % (i + 1)]);
    for (size_t i = 0; i < count; ++i)
      if (order[i] == index)
        rank = i;
    break;
  }
  }
  return step * static_cast<float>(rank);
}

enum struct UnitProp : size_t { X, Y, Opacity, Scale };
constexpr size_t kUnitKeyBase = 1000;
inline size_t unit_key(size_t index, UnitProp prop) {
  return kUnitKeyBase + index * 4 + static_cast<size_t>(prop);
}

struct HasTextUnitMotion : BaseComponent {
  TextUnitMotion cfg;
  TextUnitCache cache;
  std::vector<UnitSpan> spans;
  std::vector<std::string> units;
  std::vector<std::string> last;
  bool primed = false;
  size_t seed = 0;
};

struct UnitDraw {
  float x = 0.f;
  float y = 0.f;
  float opacity = 1.f;
  float scale = 1.f;
};

} // namespace ui
} // namespace afterhours
