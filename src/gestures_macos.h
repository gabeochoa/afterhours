#pragma once

// Trackpad gestures on macOS: pinch, rotate, smart magnify and swipe.
//
// Nothing below the app can see these otherwise: raylib's gesture module
// drives off one synthetic touch point so PINCH_IN/OUT never fire on desktop,
// GLFW's content view does not implement -magnifyWithEvent: so the event dies
// in the responder chain, and a native pinch is not a scroll event (the
// ctrl+wheel convention is browsers synthesising one for web content).
//
// What an app gets is the gesture, not its residue. This used to be two
// atomics -- an accumulated delta and a bool -- which threw away
// locationInWindow, collapsed began/changed/ended/cancelled into that bool,
// did not say which window the gesture belonged to, and drained on read, so
// exactly one reader per frame got it and a second read zero with no way to
// tell that from stillness. A delta alone cannot name the pane under the
// fingers honestly: the current pointer is close until the delta spans a slow
// frame or the hand drifts across a pane boundary mid-gesture, and then the
// zoom anchors somewhere the fingers never were. A threshold with hysteresis
// needs the gesture's own start and cumulative scale, which a bool and a
// drained delta force every app to reconstruct and get subtly wrong at
// cancellation.
//
// So: phase, the anchor the gesture began at, where it is now, cumulative
// since it began, and this frame's delta, the same for every reader in the
// frame. Smart magnify, rotate and swipe are the same monitor with more masks.
//
// Who installs it. The sokol backend does, when it creates the window, from
// its Objective-C++ translation unit (backends/sokol/window_macos.h), so a
// Metal app needs no macro and no build change -- partly because nothing
// announced the opt-in existed, an app filed the tokens and shipped no pinch.
// Raylib still needs AFTER_HOURS_ENABLE_MACOS_GESTURES with
// `-fblocks -framework AppKit`, because that backend has no Objective-C++
// unit to put a monitor in and forcing one on twenty projects so one can
// pinch is the wrong trade; its init_window installs it then, so nobody has
// to remember a call either way.
//
// Points are the content view's, top-left, logical. input:: converts them
// through the letterbox; a monitor cannot see it.

#include <cstdint>
#include <mutex>
#include <optional>

#include "frame_loop.h"
#include "mouse_edges.h"

// Deliberately not logging.h: the sokol implementation unit includes this
// after AppKit, whose syslog macros rewrite LOG_INFO out from under it.
#include <cstdio>

namespace afterhours {
namespace gestures {

enum class Phase { None, Began, Changed, Ended, Cancelled };

struct Pinch {
  Phase phase = Phase::None;
  float anchor_x = 0.f; // where the fingers were when it began
  float anchor_y = 0.f;
  float x = 0.f; // and where they are now
  float y = 0.f;
  // Magnification since it began, in NSEvent units: 0.30 is a third bigger
  // than the gesture started, which is the number a threshold is written
  // against. scale() is the same thing as a factor.
  float cumulative = 0.f;
  float delta = 0.f; // this frame's, the same for every reader
  std::uint64_t id = 0;
  long window = 0; // NSWindow windowNumber, 0 when there was no window
  bool content_space = false;
  float scale() const { return 1.f + cumulative; }
  bool active() const {
    return phase == Phase::Began || phase == Phase::Changed;
  }
};

struct Rotate {
  Phase phase = Phase::None;
  float anchor_x = 0.f;
  float anchor_y = 0.f;
  float x = 0.f;
  float y = 0.f;
  float cumulative = 0.f; // degrees since it began
  float delta = 0.f;
  std::uint64_t id = 0;
  long window = 0;
  bool content_space = false;
  bool active() const {
    return phase == Phase::Began || phase == Phase::Changed;
  }
};

// A two-finger double tap: no scale of its own, because what it means is
// "the thing under this point, fitted".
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
    // An ended gesture is shown for the frame that read it and then is
    // gone, so the next frame does not have to tell an old end from a new
    // one. Its id is what says which gesture it was.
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

/// This frame's pinch, the same for every reader.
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

/// The old spelling: this frame's delta, once. Kept because consumers
/// compose `zoom *= 1 + delta` with it, and made frame-stable underneath so
/// calling it does not take the gesture away from pinch() readers.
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
  const bool installed = s.monitor_installed;
  const bool attempted = s.monitor_attempted;
  s.pinch = {};
  s.rotate = {};
  s.pending_smart.reset();
  s.pending_swipe.reset();
  s.smart_snapshot.reset();
  s.swipe_snapshot.reset();
  s.has_discrete = false;
  s.legacy_delta_taken = false;
  s.monitor_installed = installed;
  s.monitor_attempted = attempted;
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
// NSEventType values, spelled out rather than included, to keep AppKit
// headers out of a C++ TU.
inline constexpr unsigned long TYPE_ROTATE = 18;
inline constexpr unsigned long TYPE_MAGNIFY = 30;
inline constexpr unsigned long TYPE_SWIPE = 31;
inline constexpr unsigned long TYPE_SMART_MAGNIFY = 32;
inline constexpr unsigned long long GESTURE_MASK =
    (1ULL << TYPE_ROTATE) | (1ULL << TYPE_MAGNIFY) | (1ULL << TYPE_SWIPE) |
    (1ULL << TYPE_SMART_MAGNIFY);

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

/// Call once after the window exists. Idempotent, and raylib's init_window
/// already does it.
///
/// A *local* monitor sees events headed for this app and hands them back
/// untouched, so nothing downstream loses the event -- unlike swallowing it or
/// subclassing the view.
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
      (id)ns_event, add, detail::GESTURE_MASK, ^id(id event) {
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
            // Bottom-left window coordinates to the content's top-left,
            // which is the space every other point here is in.
            x = static_cast<float>(at.x - frame.origin.x);
            y = static_cast<float>(frame.size.height -
                                   (at.y - frame.origin.y));
          }
        }
        if (type == detail::TYPE_MAGNIFY) {
          detail::note_pinch(
              phase,
              static_cast<float>(reinterpret_cast<GetDouble>(objc_msgSend)(
                  event, sel("magnification"))),
              x, y, number);
        } else if (type == detail::TYPE_ROTATE) {
          detail::note_rotate(phase,
                              reinterpret_cast<GetFloat>(objc_msgSend)(
                                  event, sel("rotation")),
                              x, y, number);
        } else if (type == detail::TYPE_SMART_MAGNIFY) {
          detail::note_smart_magnify({x, y, number, false});
        } else if (type == detail::TYPE_SWIPE) {
          detail::note_swipe(
              {static_cast<float>(reinterpret_cast<GetDouble>(objc_msgSend)(
                   event, sel("deltaX"))),
               static_cast<float>(reinterpret_cast<GetDouble>(objc_msgSend)(
                   event, sel("deltaY"))),
               x, y, number, false});
        }
        // An on-demand loop is asleep for exactly this: nothing else about
        // a gesture looks like input it already knows to wake for.
        frame_loop::request_frame();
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

/// No monitor to install from here. On sokol the backend installs its own
/// when it creates the window, so availability below can still become
/// Available in a build that never defined the macro.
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
