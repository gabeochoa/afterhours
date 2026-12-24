#pragma once

// macOS trackpad gestures; points are top-left logical, converted to content
// space by input::. Raylib needs AFTER_HOURS_ENABLE_MACOS_GESTURES and
// -fblocks -framework AppKit; the sokol backend installs its own monitor.

#include <cstdint>
#include <mutex>
#include <optional>

#include "mouse_edges.h"

// Not logging.h: AppKit's syslog macros rewrite LOG_INFO in the sokol TU.
#include <cstdio>

namespace afterhours {
namespace gestures {

enum class Phase { None, Began, Changed, Ended, Cancelled };

struct TrackedGesture {
  Phase phase = Phase::None;
  float anchor_x = 0.f, anchor_y = 0.f; // where it began
  float x = 0.f, y = 0.f;
  float cumulative = 0.f; // since it began (magnification, or degrees)
  float delta = 0.f;      // this frame's, the same for every reader
  std::uint64_t id = 0;
  long window = 0; // NSWindow windowNumber, 0 if none
  bool content_space = false;
  bool active() const {
    return phase == Phase::Began || phase == Phase::Changed;
  }
};
struct Pinch : TrackedGesture {
  float scale() const { return 1.f + cumulative; }
};
struct Rotate : TrackedGesture {};

struct SmartMagnify {
  float x = 0.f;
  float y = 0.f;
  long window = 0;
  bool content_space = false;
};

struct Swipe {
  float dx = 0.f; // AppKit's deltaX/deltaY: a direction, not a distance
  float dy = 0.f;
  float x = 0.f;
  float y = 0.f;
  long window = 0;
  bool content_space = false;
};

namespace detail {

template <typename Gesture> struct Track {
  Gesture current;
  Gesture snapshot;
  float pending_delta = 0.f;
  std::uint64_t snapshot_frame = 0;
  bool has_snapshot = false;
  std::uint64_t next_id = 1;
};

struct State {
  std::mutex mutex;
  Track<Pinch> pinch;
  Track<Rotate> rotate;
  std::optional<SmartMagnify> pending_smart;
  std::optional<Swipe> pending_swipe;
  std::optional<SmartMagnify> smart_snapshot;
  std::optional<Swipe> swipe_snapshot;
  std::uint64_t discrete_frame = 0;
  bool has_discrete = false;
  std::uint64_t legacy_delta_frame = 0;
  bool legacy_delta_taken = false;
  bool monitor_installed = false;
  bool monitor_attempted = false;
};
inline State &state() {
  static State s;
  return s;
}

template <typename Gesture>
inline void note(Track<Gesture> &track, Phase phase, float delta, float x,
                 float y, long window, bool content_space) {
  if (phase == Phase::None)
    phase = Phase::Changed;
  const bool starting = phase == Phase::Began || !track.current.active();
  if (starting && (phase == Phase::Ended || phase == Phase::Cancelled))
    return; // an end with no gesture is somebody else's
  if (starting) {
    track.current = {};
    track.current.id = track.next_id++;
    track.current.anchor_x = x;
    track.current.anchor_y = y;
    track.current.window = window;
    track.current.content_space = content_space;
  }
  track.current.phase = phase;
  track.current.x = x;
  track.current.y = y;
  track.current.cumulative += delta;
  track.pending_delta += delta;
}

template <typename Gesture> inline Gesture snapshot_of(Track<Gesture> &track) {
  const std::uint64_t now = mouse_edges::frame();
  if (!track.has_snapshot || track.snapshot_frame != now) {
    track.snapshot = track.current;
    track.snapshot.delta = track.pending_delta;
    track.pending_delta = 0.f;
    track.snapshot_frame = now;
    track.has_snapshot = true;
    // Shown for the frame that read it, then gone.
    if (track.current.phase == Phase::Ended ||
        track.current.phase == Phase::Cancelled)
      track.current = {};
  }
  return track.snapshot;
}

inline void note_pinch(Phase phase, float delta, float x, float y, long window,
                       bool content_space = false) {
  auto &s = state();
  std::lock_guard lock(s.mutex);
  note(s.pinch, phase, delta, x, y, window, content_space);
}
inline void note_rotate(Phase phase, float degrees, float x, float y,
                        long window, bool content_space = false) {
  auto &s = state();
  std::lock_guard lock(s.mutex);
  note(s.rotate, phase, degrees, x, y, window, content_space);
}
inline void note_smart_magnify(SmartMagnify event) {
  auto &s = state();
  std::lock_guard lock(s.mutex);
  s.pending_smart = event;
}
inline void note_swipe(Swipe event) {
  auto &s = state();
  std::lock_guard lock(s.mutex);
  s.pending_swipe = event;
}
inline void mark_monitor_installed() {
  auto &s = state();
  std::lock_guard lock(s.mutex);
  s.monitor_installed = true;
  s.monitor_attempted = true;
}

inline void discrete_snapshot(State &s) {
  const std::uint64_t now = mouse_edges::frame();
  if (s.has_discrete && s.discrete_frame == now)
    return;
  s.smart_snapshot = s.pending_smart;
  s.swipe_snapshot = s.pending_swipe;
  s.pending_smart.reset();
  s.pending_swipe.reset();
  s.discrete_frame = now;
  s.has_discrete = true;
}

} // namespace detail

inline Pinch pinch() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return detail::snapshot_of(s.pinch);
}
inline Rotate rotate() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return detail::snapshot_of(s.rotate);
}
inline std::optional<SmartMagnify> smart_magnify() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  detail::discrete_snapshot(s);
  return s.smart_snapshot;
}
inline std::optional<Swipe> swipe() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  detail::discrete_snapshot(s);
  return s.swipe_snapshot;
}

inline float consume_pinch_delta() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  const Pinch now = detail::snapshot_of(s.pinch);
  const std::uint64_t frame = mouse_edges::frame();
  if (s.legacy_delta_taken && s.legacy_delta_frame == frame)
    return 0.f;
  s.legacy_delta_taken = true;
  s.legacy_delta_frame = frame;
  return now.delta;
}
inline bool is_pinching() { return pinch().active(); }

inline void reset() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.pinch = {};
  s.rotate = {};
  s.pending_smart.reset();
  s.pending_swipe.reset();
  s.smart_snapshot.reset();
  s.swipe_snapshot.reset();
  s.has_discrete = false;
  s.legacy_delta_taken = false;
}

enum class Availability { Available, Unavailable, Unknown };

#if defined(__APPLE__) && defined(AFTER_HOURS_ENABLE_MACOS_GESTURES)

} // namespace gestures
} // namespace afterhours

#include <objc/message.h>
#include <objc/objc.h>
#include <objc/runtime.h>

namespace afterhours {
namespace gestures {

namespace detail {
inline constexpr unsigned long kTypeRotate = 18;
inline constexpr unsigned long kTypeMagnify = 30;
inline constexpr unsigned long kTypeSwipe = 31;
inline constexpr unsigned long kTypeSmartMagnify = 32;
inline constexpr unsigned long long kGestureMask =
    (1ULL << kTypeRotate) | (1ULL << kTypeMagnify) | (1ULL << kTypeSwipe) |
    (1ULL << kTypeSmartMagnify);

struct NSPointLike {
  double x, y;
};
struct NSRectLike {
  NSPointLike origin;
  struct {
    double width, height;
  } size;
};

inline Phase phase_of(unsigned long phase) {
  if (phase & (1UL << 4))
    return Phase::Cancelled;
  if (phase & (1UL << 3))
    return Phase::Ended;
  if (phase & (1UL << 0))
    return Phase::Began;
  if (phase & ((1UL << 1) | (1UL << 2)))
    return Phase::Changed;
  return Phase::None; // may-begin, or an event with no phase at all
}
} // namespace detail

// Local monitor; hands every event back untouched.
inline void install_pinch_monitor() {
  {
    auto &s = detail::state();
    std::lock_guard lock(s.mutex);
    if (s.monitor_installed)
      return;
    s.monitor_attempted = true;
  }

  Class ns_event = objc_getClass("NSEvent");
  if (!ns_event)
    return; // headless or a non-Cocoa build; no trackpad is normal

  using AddMonitorFn = id (*)(id, SEL, unsigned long long, id (^)(id));
  const SEL add =
      sel_registerName("addLocalMonitorForEventsMatchingMask:handler:");
  if (!class_respondsToSelector(object_getClass((id)ns_event), add)) {
    std::fprintf(stderr, "gestures: NSEvent has no local event monitor "
                         "API; pinch will always read nothing.\n");
    return;
  }

  reinterpret_cast<AddMonitorFn>(objc_msgSend)(
      (id)ns_event, add, detail::kGestureMask, ^id(id event) {
        const auto sel = [](const char *name) { return sel_registerName(name); };
        using GetULong = unsigned long (*)(id, SEL);
        using GetLong = long (*)(id, SEL);
        using GetDouble = double (*)(id, SEL);
        using GetFloat = float (*)(id, SEL);
        using GetId = id (*)(id, SEL);
        using GetPoint = detail::NSPointLike (*)(id, SEL);
        using GetRect = detail::NSRectLike (*)(id, SEL);
        const unsigned long type =
            reinterpret_cast<GetULong>(objc_msgSend)(event, sel("type"));
        const unsigned long raw_phase =
            reinterpret_cast<GetULong>(objc_msgSend)(event, sel("phase"));
        if (raw_phase & (1UL << 5))
          return event; // may-begin: the fingers have not decided
        const Phase phase = detail::phase_of(raw_phase);
        const detail::NSPointLike at =
            reinterpret_cast<GetPoint>(objc_msgSend)(event,
                                                     sel("locationInWindow"));
        id window = reinterpret_cast<GetId>(objc_msgSend)(event, sel("window"));
        long number = 0;
        float x = static_cast<float>(at.x), y = static_cast<float>(at.y);
        if (window) {
          number = reinterpret_cast<GetLong>(objc_msgSend)(
              window, sel("windowNumber"));
          id content =
              reinterpret_cast<GetId>(objc_msgSend)(window, sel("contentView"));
          if (content) {
            const detail::NSRectLike frame =
                reinterpret_cast<GetRect>(objc_msgSend)(content, sel("frame"));
            x = static_cast<float>(at.x - frame.origin.x);
            y = static_cast<float>(frame.size.height -
                                   (at.y - frame.origin.y));
          }
        }
        if (type == detail::kTypeMagnify) {
          detail::note_pinch(
              phase,
              static_cast<float>(reinterpret_cast<GetDouble>(objc_msgSend)(
                  event, sel("magnification"))),
              x, y, number);
        } else if (type == detail::kTypeRotate) {
          detail::note_rotate(phase,
                              reinterpret_cast<GetFloat>(objc_msgSend)(
                                  event, sel("rotation")),
                              x, y, number);
        } else if (type == detail::kTypeSmartMagnify) {
          detail::note_smart_magnify({x, y, number, false});
        } else if (type == detail::kTypeSwipe) {
          detail::note_swipe(
              {static_cast<float>(reinterpret_cast<GetDouble>(objc_msgSend)(
                   event, sel("deltaX"))),
               static_cast<float>(reinterpret_cast<GetDouble>(objc_msgSend)(
                   event, sel("deltaY"))),
               x, y, number, false});
        }
        return event; // pass it on
      });

  detail::mark_monitor_installed();
}

inline Availability gesture_availability() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  if (s.monitor_installed)
    return Availability::Available;
  if (s.monitor_attempted)
    return Availability::Unavailable;
  return Availability::Unknown;
}

#else

inline void install_pinch_monitor() {}

inline Availability gesture_availability() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.monitor_installed ? Availability::Available
                             : Availability::Unavailable;
}

#endif

} // namespace gestures
} // namespace afterhours
