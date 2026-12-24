#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>

#include "../animation.h"
#include "extension.h"

namespace afterhours {
namespace ui {
namespace imm {

struct IndexSlide {
  int delta = 0;
  int direction = 0; // -1, 0 or +1
  float from_x = 0.f;
};

inline IndexSlide index_delta_slide(size_t previous, size_t current,
                                    float distance, size_t count = 0) {
  long long delta = static_cast<long long>(current) -
                    static_cast<long long>(previous);
  if (count > 1) {
    const long long n = static_cast<long long>(count);
    delta %= n;
    if (delta > n / 2)
      delta -= n;
    else if (delta < -(n / 2))
      delta += n;
  }
  const int direction = delta > 0 ? 1 : delta < 0 ? -1 : 0;
  return {static_cast<int>(delta), direction,
          static_cast<float>(direction) * std::fabs(distance)};
}

namespace detail {

// 910+: config rules 0.., modal 900, text units 1000+.
enum struct WidgetTrack : size_t {
  DropdownFade = 910,
  DropdownMove,
  TabIndicator,
};

template <typename T>
inline motion::Track<T> &widget_track(Entity &entity, WidgetTrack key) {
  return entity.addComponentIfMissing<motion::HasTracks>()
      .template track<T>(static_cast<size_t>(key));
}

inline motion::Mode widget_fade_mode() {
  return motion::ease(0.15f, motion::ease_out_strong());
}

inline float aim_widget_transform(motion::Track<float> &track, float goal,
                                  motion::Mode mode) {
  track.reduced_fade(false);
  if (!track.started() || motion::is_instant() || motion::is_reduced())
    track.from(goal);
  else if (track.target() != goal)
    track.to(goal, std::move(mode));
  return track.value();
}

inline float aim_widget_fade(motion::Track<float> &track, float goal,
                             motion::Mode mode) {
  track.reduced_fade(true);
  if (!track.started() || motion::is_instant())
    track.from(goal);
  else if (track.target() != goal)
    track.to(goal, motion::is_reduced() ? widget_fade_mode() : std::move(mode));
  return std::clamp(track.value(), 0.f, 1.f);
}

inline bool widget_colours_match(ColorType a, ColorType b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline ColorType aim_widget_colour(motion::Track<ColorType> &track,
                                   ColorType goal, motion::Mode mode) {
  track.reduced_fade(true);
  if (!track.started() || motion::is_instant())
    track.from(goal);
  else if (!widget_colours_match(track.target(), goal))
    track.to(goal, motion::is_reduced() ? widget_fade_mode() : std::move(mode));
  return track.value();
}

inline void ensure_widget_tracks_advance() {
  if (track_advance_registered())
    return;
  track_advance_registered() = true;
  register_ui_extension_system(
      [] { return std::make_unique<motion::AdvanceTracks>(); });
}
inline const bool kWidgetTracksAutoRegistered = [] {
  ensure_widget_tracks_advance();
  return true;
}();

} // namespace detail
} // namespace imm
} // namespace ui
} // namespace afterhours
