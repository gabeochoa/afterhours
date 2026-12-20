#pragma once

// Driving text units: the half that really owns animation tracks. Component
// init calls update_text_units when a config carries unit motion, and the
// renderer reads the tracks back, so those two include this header and a
// config-only TU does not.

#include <cstddef>
#include <string>
#include <vector>

#include "../animation/store.h"
#include "text_unit_motion_types.h"

namespace afterhours {
namespace ui {

inline void update_text_units(Entity &entity, const std::string &label) {
  auto &st = entity.get<HasTextUnitMotion>();
  auto &tracks = entity.addComponentIfMissing<motion::HasTracks>();
  st.spans = st.cache.get(label, st.cfg.unit);
  st.units.clear();
  for (const UnitSpan &sp : st.spans)
    st.units.push_back(label.substr(sp.begin, sp.size()));

  const motion::Timeline ease{.keys = {{0.f, 0.f}, {st.cfg.duration, 1.f}},
                              .curve = motion::curves::ease_out_quad};
  size_t changed = 0;
  std::vector<size_t> changed_indices;
  for (size_t i = 0; i < st.units.size(); ++i)
    if (!st.primed || i >= st.last.size() || st.last[i] != st.units[i])
      changed_indices.push_back(i);
  for (size_t i : changed_indices) {
    const float delay =
        stagger_delay(changed, changed_indices.size(), st.cfg.stagger, st.cfg.order, st.seed);
    ++changed;
    auto start = [&](UnitProp prop, float from_value, float to_value) {
      auto &tr = tracks.track<float>(unit_key(i, prop));
      if (tr.active())
        tr.to(to_value, ease);
      else
        tr.from(from_value).to(to_value, ease).delay(delay);
    };
    start(UnitProp::X, st.cfg.from_x, 0.f);
    start(UnitProp::Y, st.cfg.from_y, 0.f);
    start(UnitProp::Opacity, st.cfg.from_opacity, 1.f);
    start(UnitProp::Scale, st.cfg.from_scale, 1.f);
  }
  st.primed = true;
  st.last = st.units;
}

inline void restart_text_units(Entity &entity) {
  if (entity.has<HasTextUnitMotion>()) {
    auto &st = entity.get<HasTextUnitMotion>();
    st.primed = false;
    ++st.seed;
  }
}

inline UnitDraw unit_draw(const Entity &entity, size_t index) {
  UnitDraw d;
  if (!entity.has<motion::HasTracks>())
    return d;
  const auto &floats = entity.get<motion::HasTracks>().floats;
  const auto read = [&](UnitProp p, float fallback) {
    auto it = floats.find(unit_key(index, p));
    return it == floats.end() ? fallback : it->second.value_or(fallback);
  };
  d.x = read(UnitProp::X, 0.f);
  d.y = read(UnitProp::Y, 0.f);
  d.opacity = read(UnitProp::Opacity, 1.f);
  d.scale = read(UnitProp::Scale, 1.f);
  return d;
}

inline bool text_units_active(const Entity &entity) {
  if (!entity.has<HasTextUnitMotion>() || !entity.has<motion::HasTracks>())
    return false;
  const auto &floats = entity.get<motion::HasTracks>().floats;
  for (const auto &[key, track] : floats)
    if (key >= kUnitKeyBase && track.active())
      return true;
  return false;
}

} // namespace ui
} // namespace afterhours
