#pragma once

#include <memory>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>

#include "../../core/system.h"
#include "../profiling.h"
#include "track.h"

namespace afterhours {
namespace motion {

inline bool &paused_flag() {
  static bool v = false;
  return v;
}
inline float &time_scale_ref() {
  static float v = 1.f;
  return v;
}
inline void pause(bool on) { paused_flag() = on; }
inline bool is_paused() { return paused_flag(); }
inline void set_time_scale(float scale) {
  time_scale_ref() = std::max(scale, 0.f);
}
inline float time_scale() { return time_scale_ref(); }
inline float scaled_dt(float dt) {
  return is_paused() ? 0.f : dt * time_scale();
}

struct HasTracks : BaseComponent {
  std::unordered_map<size_t, Track<float>> floats;
  std::unordered_map<size_t, Track<Vector2Type>> vec2s;
  std::unordered_map<size_t, Track<RectangleType>> rects;
  std::unordered_map<size_t, Track<ColorType>> colors;

  template <typename T> Track<T> &track(size_t key) {
    if constexpr (std::is_same_v<T, float>)
      return floats[key];
    else if constexpr (std::is_same_v<T, Vector2Type>)
      return vec2s[key];
    else if constexpr (std::is_same_v<T, RectangleType>)
      return rects[key];
    else
      return colors[key];
  }

  void advance(float dt) {
    for (auto &[k, t] : floats)
      t.advance(dt);
    for (auto &[k, t] : vec2s)
      t.advance(dt);
    for (auto &[k, t] : rects)
      t.advance(dt);
    for (auto &[k, t] : colors)
      t.advance(dt);
  }

  bool any_moving() const {
    auto moving = [](const auto &tracks) {
      for (const auto &[k, t] : tracks)
        if (t.moving())
          return true;
      return false;
    };
    return moving(floats) || moving(vec2s) || moving(rects) ||
           moving(colors);
  }

  std::optional<float> next_delay() const {
    std::optional<float> best;
    auto consider = [&best](const auto &tracks) {
      for (const auto &[k, t] : tracks)
        if (const auto delay = t.delay_remaining();
            delay && (!best || *delay < *best))
          best = delay;
    };
    consider(floats);
    consider(vec2s);
    consider(rects);
    consider(colors);
    return best;
  }

  size_t size() const {
    return floats.size() + vec2s.size() + rects.size() + colors.size();
  }
};

struct MotionRoot : BaseComponent {};

inline Entity &root_entity() {
  if (!EntityHelper::has_singleton<MotionRoot>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    e.addComponent<MotionRoot>();
    EntityHelper::registerSingleton<MotionRoot>(e);
  }
  return EntityHelper::get_singleton<MotionRoot>().get();
}

template <typename E> size_t track_key(E key) {
  const size_t type_salt = std::hash<std::type_index>{}(std::type_index(typeid(E)));
  return (type_salt * 1099511628211ull) ^ static_cast<size_t>(key);
}

template <typename T = float, typename E> Track<T> &anim(E key) {
  return root_entity().addComponentIfMissing<HasTracks>().track<T>(track_key(key));
}

template <typename T = float, typename E> Track<T> &anim(E key, EntityID id) {
  return EntityHelper::getEntityForIDEnforce(id)
      .addComponentIfMissing<HasTracks>()
      .track<T>(track_key(key));
}

struct AdvanceTracks : System<HasTracks> {
  size_t total = 0;
  bool moving = false;
  std::optional<float> delay;
  void once(const float) override {
    total = 0;
    moving = false;
    delay.reset();
  }
  void for_each_with(Entity &, HasTracks &tracks, const float dt) override {
    tracks.advance(scaled_dt(dt));
    total += tracks.size();
    moving = moving || tracks.any_moving();
    if (const auto next = tracks.next_delay();
        next && (!delay || *next < *delay))
      delay = next;
  }

  // Motion says so itself, instead of a host enumerating the animated things
  // by hand and missing the one that was added last. A track still in its
  // delay is a deadline rather than a continuous demand, and a paused or
  // zero-scaled clock declares neither, because nothing here will change
  // however long the host waits.
  bool wants_continuous_frames() const override {
    return moving && !is_paused() && time_scale() > 0.f;
  }
  std::optional<double> next_frame_at() const override {
    if (!delay || is_paused() || !(time_scale() > 0.f))
      return std::nullopt;
    return frame_loop::now_seconds() +
           static_cast<double>(*delay) / time_scale();
  }
  frame_loop::FrameReason frame_reason() const override {
    return frame_loop::FrameReason::Animation;
  }
  void after(const float) override {
    AFTERHOURS_PROFILE_COUNTER(profiling::default_collector(), "motion.tracks",
                               "count", static_cast<double>(total));
  }
};

inline void register_update_systems(SystemManager &sm) {
  sm.register_update_system(std::make_unique<AdvanceTracks>());
}

} // namespace motion
} // namespace afterhours
