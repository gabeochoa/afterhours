#pragma once

#include <memory>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>

#include "../../core/system.h"
#include "../../frame_loop.h"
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
inline float &max_dt_ref() {
  static float v = 0.1f;
  return v;
}
// A hitch, a debugger stop or a window drag should not teleport every
// animation to its end. 0 turns the ceiling off (a test stepping whole
// seconds through AdvanceTracks wants that).
inline void set_max_dt(float seconds) { max_dt_ref() = std::max(seconds, 0.f); }
inline float max_dt() { return max_dt_ref(); }
inline float scaled_dt(float dt) {
  if (!std::isfinite(dt) || dt < 0.f)
    dt = 0.f;
  if (is_paused())
    return 0.f;
  dt *= time_scale();
  return max_dt() > 0.f ? std::min(dt, max_dt()) : dt;
}
// Active tracks at the end of the last AdvanceTracks run. One number for
// OnDemand framing and e2e's wait_for_motion; with several SystemManagers
// the last one to run wins, which is the frame that just happened.
inline size_t &active_count_ref() {
  static size_t v = 0;
  return v;
}
inline size_t active_track_count() { return active_count_ref(); }

struct HasTracks : BaseComponent {
  std::unordered_map<size_t, Track<float>> floats;
  std::unordered_map<size_t, Track<Vector2Type>> vec2s;
  std::unordered_map<size_t, Track<RectangleType>> rects;
  std::unordered_map<size_t, Track<ColorType>> colors;
  struct Timer {
    float left = 0.f;
    std::function<void()> fn;
  };
  std::vector<Timer> timers;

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
    if (!timers.empty()) {
      std::vector<Timer> due;
      for (auto &t : timers) {
        t.left -= instant_flag() ? 1e9f : dt;
        if (t.left <= 0.f)
          due.push_back(std::move(t));
      }
      std::erase_if(timers, [](const Timer &t) { return t.left <= 0.f; });
      for (auto &t : due)
        if (t.fn)
          t.fn(); // after erase: a callback may schedule the next timer
    }
  }

  bool any_active() const {
    auto any = [](const auto &m) {
      for (const auto &[k, t] : m)
        if (t.active())
          return true;
      return false;
    };
    return !timers.empty() || any(floats) || any(vec2s) || any(rects) ||
           any(colors);
  }
  size_t active_size() const {
    size_t n = timers.size();
    auto add = [&n](const auto &m) {
      for (const auto &[k, t] : m)
        n += t.active() ? 1 : 0;
    };
    add(floats); add(vec2s); add(rects); add(colors);
    return n;
  }
  // Finished tracks keep their value, which is why nothing prunes them for
  // you: a screen that knows its keys are dead can say so here.
  void prune() {
    auto drop = [](auto &m) {
      std::erase_if(m, [](const auto &kv) { return !kv.second.active(); });
    };
    drop(floats); drop(vec2s); drop(rects); drop(colors);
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

inline bool any_active(Entity &entity) {
  return entity.has<HasTracks>() && entity.get<HasTracks>().any_active();
}

// Run `fn` after motion time, not wall time: pause and time_scale apply,
// instant fires it on the next advance. Lives on the motion root, so it
// needs AdvanceTracks registered like every other track.
inline void after(float seconds, std::function<void()> fn) {
  root_entity().addComponentIfMissing<HasTracks>().timers.push_back(
      {std::max(seconds, 0.f), std::move(fn)});
  frame_loop::request_frame();
}

// A screen's motion, owned in one place. Tracks and timers made through
// the scope live on its entity, so AdvanceTracks drives them like any
// others, reset() is the whole cleanup a screen has to remember, and
// destroying the scope takes the entity with it instead of leaving keys
// on the motion root forever.
struct Scope {
  Scope() {
    Entity &e = EntityHelper::createEntity();
    e.addComponent<HasTracks>();
    id_ = e.id;
    EntityHelper::merge_entity_arrays();
  }
  ~Scope() { release(); }
  Scope(const Scope &) = delete;
  Scope &operator=(const Scope &) = delete;
  Scope(Scope &&o) noexcept : id_(o.id_) { o.id_ = -1; }
  Scope &operator=(Scope &&o) noexcept {
    if (this != &o) { release(); id_ = o.id_; o.id_ = -1; }
    return *this;
  }

  template <typename T = float, typename E> Track<T> &anim(E key) {
    return tracks().track<T>(track_key(key));
  }
  void after(float seconds, std::function<void()> fn) {
    tracks().timers.push_back({std::max(seconds, 0.f), std::move(fn)});
    frame_loop::request_frame();
  }
  bool any_active() { return tracks().any_active(); }
  void pause(bool on = true) {
    auto each = [on](auto &m) { for (auto &[k, t] : m) t.pause(on); };
    auto &t = tracks();
    each(t.floats); each(t.vec2s); each(t.rects); each(t.colors);
  }
  // Back to never-started: values, timers and keys all go. A screen that
  // wants its settled values kept should not call this.
  void reset() {
    auto &t = tracks();
    t.floats.clear(); t.vec2s.clear(); t.rects.clear(); t.colors.clear();
    t.timers.clear();
  }
  HasTracks &tracks() {
    return EntityHelper::getEntityForIDEnforce(id_)
        .addComponentIfMissing<HasTracks>();
  }
  EntityID id() const { return id_; }

private:
  void release() {
    if (id_ < 0)
      return;
    if (auto e = EntityHelper::getEntityForID(id_); e.has_value())
      e->cleanup = true;
    id_ = -1;
  }
  EntityID id_ = -1;
};

// The value a widget keeps re-aiming every frame: say where it should be,
// get where it is. Retargets only when the goal actually changes, so
// calling set() in a build does not restart the spring 60 times a second
// -- the comparison every consumer was writing by hand.
template <typename T = float> struct AnimatedValue {
  Track<T> track;
  Mode mode{Spring::smooth()};

  AnimatedValue() = default;
  explicit AnimatedValue(T initial, Mode m = Spring::smooth()) : mode(m) {
    track.from(initial);
  }
  T value() const { return track.value(); }
  T target() const { return track.target(); }
  bool active() const { return track.active(); }
  AnimatedValue &set(T goal) {
    if (!track.started())
      track.from(goal);
    else if (Components<T>::to(track.target()) != Components<T>::to(goal))
      track.to(goal, mode);
    return *this;
  }
  AnimatedValue &set(T goal, Mode m) {
    mode = std::move(m);
    return set(goal);
  }
  AnimatedValue &snap(T v) {
    track.from(v);
    return *this;
  }
  void advance(float dt) { track.advance(dt); }
};
// A tween is the same thing with a duration instead of a spring.
template <typename T = float>
inline AnimatedValue<T> tween(T initial, float seconds,
                              Easing easing = ease_out_strong()) {
  return AnimatedValue<T>{initial, ease(seconds, easing)};
}

struct AdvanceTracks : System<HasTracks> {
  size_t total = 0;
  size_t active = 0;
  void once(const float) override { total = 0; active = 0; }
  void for_each_with(Entity &, HasTracks &tracks, const float dt) override {
    tracks.advance(scaled_dt(dt));
    total += tracks.size();
    active += tracks.active_size();
  }
  void after(const float) override {
    active_count_ref() = active;
    // OnDemand: a running animation is a reason for the next frame, or the
    // window sleeps mid-slide until the mouse moves.
    if (active > 0 && !is_paused())
      frame_loop::request_frame();
    AFTERHOURS_PROFILE_COUNTER(profiling::default_collector(), "motion.tracks",
                               "count", static_cast<double>(total));
  }
};

inline void register_update_systems(SystemManager &sm) {
  sm.register_update_system(std::make_unique<AdvanceTracks>());
}

} // namespace motion
} // namespace afterhours
