#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

#include "../animation.h"
#include "extension.h"

namespace afterhours {
namespace ui {
namespace imm {

// Which way an indexed widget moved, and where its next label should come
// from. Tabs do not wrap, so they leave `count` at 0; steppers and navigation
// bars pass their count, which makes last -> first read as one step forward
// instead of a long slide backwards. `from_x` is a cue of fixed length: a
// step forward brings the next label in from the right, and the index delta
// picks that side without flinging a three-tab jump three times as far.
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

// One key range for the tracks widgets own themselves. ui_motion's config
// rules sit at 0.., modal presence at 900, and text units start at 1000, so
// a widget that also carries a caller's on_hover rule cannot collide with it.
enum struct WidgetTrack : size_t {
  DropdownFade = 910,
  DropdownMove,
  TabIndicator,
  CheckboxMark,
  CheckboxBackground,
  RadioScale,
  RadioFade,
  ToggleKnobWidth,
  SliderGrabColour,
  IndexSlideX,
  IndexSlideFade,
};

template <typename T>
inline motion::Track<T> &widget_track(Entity &entity, WidgetTrack key) {
  return entity.addComponentIfMissing<motion::HasTracks>()
      .template track<T>(static_cast<size_t>(key));
}

inline motion::Mode widget_fade_mode() {
  return motion::ease(0.15f, motion::ease_out_strong());
}

// Aim a track a widget re-states every build, and read where it is now. The
// first build snaps, because a widget appearing settled is not a state
// change worth animating. Transforms land under reduced motion; fades and
// colours keep the library's short fade, matching ui_motion.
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

// Which index a label last showed. The widget checks it while building the
// label, which is what makes a right-arrow click (after the label) and a
// left-arrow click (before it) both slide exactly once.
struct HasIndexSlide : BaseComponent {
  std::optional<size_t> last_index;
};

// The translate and opacity a stepper or navigation label should carry this
// build. A change restarts the cue from the side the selection moved
// towards; reduced motion drops the travel and keeps the fade.
inline std::pair<float, float> index_slide_values(Entity &labels,
                                                  size_t current, size_t count,
                                                  float distance) {
  auto &state = labels.addComponentIfMissing<HasIndexSlide>();
  auto &move = widget_track<float>(labels, WidgetTrack::IndexSlideX);
  auto &fade = widget_track<float>(labels, WidgetTrack::IndexSlideFade);
  if (!move.started())
    move.from(0.f);
  if (!fade.started())
    fade.from(1.f);
  if (state.last_index.has_value() && *state.last_index != current) {
    const IndexSlide slide =
        index_delta_slide(*state.last_index, current, distance, count);
    move.reduced_fade(false);
    if (motion::is_instant() || motion::is_reduced())
      move.from(0.f);
    else
      move.from(slide.from_x).to(0.f, motion::Spring::smooth());
    fade.reduced_fade(true);
    if (motion::is_instant())
      fade.from(1.f);
    else
      fade.from(0.f).to(1.f, widget_fade_mode());
  }
  state.last_index = current;
  return {move.value(), std::clamp(fade.value(), 0.f, 1.f)};
}

// A widget track nobody advances is a frozen widget, and the imm widgets do
// not make the caller include ui_motion first. The shared flag keeps this to
// one AdvanceTracks per UI tree however many headers ask for it.
inline void ensure_widget_tracks_advance() {
  if (track_advance_registered())
    return;
  track_advance_registered() = true;
  register_ui_extension_system(
      [] { return std::make_unique<motion::AdvanceTracks>(); });
}
inline const bool WIDGET_TRACKS_AUTO_REGISTERED = [] {
  ensure_widget_tracks_advance();
  return true;
}();

} // namespace detail
} // namespace imm
} // namespace ui
} // namespace afterhours
