#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace afterhours::file_drop {

// A drop destination, not just a queue of paths.
//
// Bare paths cannot answer any of the questions a drop asks: which pane was
// it aimed at, what should highlight while it hovers, can this app take it
// or does it owe the person a sentence, and where do pixels dragged out of
// a browser land when there is no file behind them. So a drag arrives as
// events, and the path queue below stays for the apps that only ever wanted
// the paths.
//
// Points are content space -- logical pixels, top-left origin, the space
// the UI lays out in -- never framebuffer pixels or window coordinates.
// Types are what the source declared (UTIs on macOS), which is all that is
// known until the drop: a lazy or promised source has not written the data
// behind them yet, and refusing it for that is final, because the OS does
// not ask a destination twice. Data is read at perform, and only there.

enum class EventType {
  Entered,
  Moved,
  Exited,
  Performed,
  Cancelled, // ended over the window without performing: Escape, a refusal
};

// Pixels with no file behind them, in their own format where the source
// offered one an image decoder reads. `type` is the UTI they arrived as
// (public.png, public.jpeg, com.compuserve.gif, org.webmproject.webp); a
// TIFF-only source is converted to PNG rather than handed over unreadable.
// Nothing is written to disk for you, and no size is refused here: an
// oversize picture should earn the app's sentence, not vanish in a backend.
struct Image {
  std::string type;
  std::vector<uint8_t> bytes;
};

struct Event {
  EventType type = EventType::Performed;
  float x = 0.f;
  float y = 0.f;
  bool has_point = false;
  // Declared, not read. Empty where the backend never said (a path-only
  // backend, or a drop an app injected itself).
  std::vector<std::string> types;
  // Items in the drag, as far as the source has admitted. A promised source
  // may only be countable at perform, so this is a floor while hovering.
  size_t count = 0;
  // Performed only. Every file the drop carried, unsupported ones included:
  // accepting a drop and explaining it is the app's job, and a destination
  // that filters here makes a zip look like the app takes no drops at all.
  // Empty on a performed event means the data behind the types never became
  // readable, which is also worth a sentence.
  std::vector<std::string> paths;
  std::vector<Image> images;
};

// What the backend that is running can actually do, said rather than
// discovered by a highlight that never lights.
enum class Support {
  PathsOnly,   // performed paths, no hover, no types, no image bytes
  Destination, // the whole sequence above
};

namespace detail {
struct State {
  std::mutex mutex;
  std::vector<std::string> pending;
  std::vector<Event> queued;
  std::optional<Event> hovering;
  bool enabled = false;
  Support support = Support::PathsOnly;
};
inline State &state() {
  static State s;
  return s;
}

// A drag nobody drains must not grow without bound -- image bytes least of
// all, since an app still reading the path queue never asks for them. Moves
// coalesce into the last one, so this is gestures rather than pointer
// samples, and the oldest gesture goes first.
inline constexpr size_t MAX_QUEUED_EVENTS = 32;
} // namespace detail

inline void set_enabled(bool enabled) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.enabled = enabled;
  if (!enabled) {
    s.pending.clear();
    s.queued.clear();
    s.hovering.reset();
  }
}

inline bool enabled() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.enabled;
}

inline Support support() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.support;
}

// Backends say what they installed; an app asks support().
inline void set_support(Support support) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.support = support;
}

// One drag event, from a backend destination or an app's own. A performed
// event also feeds the path queue below, so an app that has not moved to
// events keeps working -- and an app reading both gets the paths twice, so
// pick one.
inline void push_event(Event event) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  if (!s.enabled)
    return;
  switch (event.type) {
  case EventType::Entered:
  case EventType::Moved:
    s.hovering = event;
    break;
  case EventType::Exited:
  case EventType::Performed:
  case EventType::Cancelled:
    s.hovering.reset();
    break;
  }
  if (event.type == EventType::Performed)
    for (const std::string &path : event.paths)
      s.pending.push_back(path);
  // Pointer samples are not history. The last move is the one a frame that
  // was busy needs, and keeping every one would let a slow frame turn a
  // drag across the window into a queue of where the pointer had been.
  if (event.type == EventType::Moved && !s.queued.empty() &&
      s.queued.back().type == EventType::Moved) {
    s.queued.back() = std::move(event);
    return;
  }
  s.queued.push_back(std::move(event));
  while (s.queued.size() > detail::MAX_QUEUED_EVENTS)
    s.queued.erase(s.queued.begin());
}

// Everything since the last call, in the order it happened. Drain it every
// frame: that is what makes a highlight follow the pointer, and what keeps
// performed image bytes from sitting in the queue.
inline std::vector<Event> events() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  std::vector<Event> out;
  out.swap(s.queued);
  return out;
}

// The drag over the window right now, for a highlight that would rather ask
// than track entered/moved/exited itself.
inline std::optional<Event> hover() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.hovering;
}

inline void push_dropped_files(std::vector<std::string> paths) {
  if (paths.empty())
    return;
  Event event;
  event.type = EventType::Performed;
  event.count = paths.size();
  event.paths = std::move(paths);
  push_event(std::move(event));
}

inline bool has_dropped_files() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.enabled && !s.pending.empty();
}

inline std::vector<std::string> peek_dropped_files() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.pending;
}

inline std::vector<std::string> take_dropped_files() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  std::vector<std::string> out;
  out.swap(s.pending);
  return out;
}

inline void clear() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.pending.clear();
  s.queued.clear();
  s.hovering.reset();
  s.enabled = false;
  s.support = Support::PathsOnly;
}

} // namespace afterhours::file_drop
