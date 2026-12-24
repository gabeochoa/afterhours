#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace afterhours::file_drop {

// Points are content space (logical, top-left); types are declared, data arrives at perform.
enum class EventType {
  Entered,
  Moved,
  Exited,
  Performed,
  Cancelled, // ended over the window without performing: Escape, a refusal
};

// Own format, TIFF converted to PNG; nothing written to disk.
struct Image {
  std::string type;
  std::vector<uint8_t> bytes;
};

struct Event {
  EventType type = EventType::Performed;
  float x = 0.f;
  float y = 0.f;
  bool has_point = false;
  std::vector<std::string> types;
  size_t count = 0;
  std::vector<std::string> paths;
  std::vector<Image> images;
};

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

inline void set_support(Support support) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  s.support = support;
}

// Performed also feeds path queue, so reading both gives paths twice.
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
  if (event.type == EventType::Moved && !s.queued.empty() &&
      s.queued.back().type == EventType::Moved) {
    s.queued.back() = std::move(event);
    return;
  }
  s.queued.push_back(std::move(event));
  while (s.queued.size() > detail::MAX_QUEUED_EVENTS)
    s.queued.erase(s.queued.begin());
}

inline std::vector<Event> events() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  std::vector<Event> out;
  out.swap(s.queued);
  return out;
}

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
