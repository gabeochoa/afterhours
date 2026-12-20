#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours::latency {

enum class Outcome {
  UIAppears,
  UIDisappears,
  TextAppears,
  TextDisappears,
  FocusGained,
  FocusLost,
  PressHeld,
  HoverHeld,
};

enum class Phase { AwaitingBaseline, AwaitingEvent, AwaitingInk, Settled, Failed };

inline constexpr int INK_TOLERANCE = 24;
inline constexpr int INK_FLOOR = 40;
inline constexpr long DEADLINE_FRAMES = 600;
// The outcome reads what the render pass produced and the pixels come from
// that same present, so any lag here would credit unrelated ink.
inline constexpr long RENDER_LAG_FRAMES = 0;

struct Frame {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> luma;

  static Frame from_rgba(int width, int height, const std::uint8_t *rgba,
                         std::size_t bytes) {
    Frame out;
    const std::size_t pixels =
        width > 0 && height > 0
            ? static_cast<std::size_t>(width) * static_cast<std::size_t>(height)
            : 0;
    if (rgba == nullptr || pixels == 0 || bytes != pixels * 4)
      return out;
    out.width = width;
    out.height = height;
    out.luma.resize(pixels);
    for (std::size_t i = 0; i < pixels; ++i) {
      const std::size_t p = i * 4;
      out.luma[i] = static_cast<std::uint8_t>(
          (77u * rgba[p] + 150u * rgba[p + 1] + 29u * rgba[p + 2]) >> 8u);
    }
    return out;
  }

  bool valid() const {
    return width > 0 && height > 0 &&
           luma.size() == static_cast<std::size_t>(width) *
                              static_cast<std::size_t>(height);
  }

  bool flat() const {
    return !valid() ||
           std::all_of(luma.begin() + 1, luma.end(),
                       [first = luma.front()](std::uint8_t value) {
                         return value == first;
                       });
  }

  int background() const {
    std::array<int, 256> histogram{};
    for (std::uint8_t value : luma)
      ++histogram[value];
    return static_cast<int>(std::distance(
        histogram.begin(), std::max_element(histogram.begin(), histogram.end())));
  }

  int ink() const {
    if (!valid())
      return 0;
    const int ground = background();
    return static_cast<int>(std::count_if(
        luma.begin(), luma.end(), [ground](std::uint8_t value) {
          return std::abs(static_cast<int>(value) - ground) > INK_TOLERANCE;
        }));
  }

  Frame crop(int x, int y, int w, int h) const {
    Frame out;
    if (!valid())
      return out;
    const int x0 = std::max(0, x), y0 = std::max(0, y);
    const int x1 = std::min(width, x + w), y1 = std::min(height, y + h);
    if (x1 <= x0 || y1 <= y0)
      return out;
    out.width = x1 - x0;
    out.height = y1 - y0;
    out.luma.reserve(static_cast<std::size_t>(out.width) *
                     static_cast<std::size_t>(out.height));
    for (int row = y0; row < y1; ++row)
      out.luma.insert(out.luma.end(),
                      luma.begin() + static_cast<std::ptrdiff_t>(row) * width + x0,
                      luma.begin() + static_cast<std::ptrdiff_t>(row) * width + x1);
    return out;
  }
};

struct Difference {
  int changed = 0;
  int ink_gained = 0;
  int ink_lost = 0;
};

inline std::optional<Difference> difference(const Frame &before,
                                            const Frame &after) {
  if (!before.valid() || !after.valid() || before.width != after.width ||
      before.height != after.height || before.luma.size() != after.luma.size())
    return std::nullopt;
  const int before_ground = before.background();
  const int after_ground = after.background();
  Difference out;
  for (std::size_t i = 0; i < before.luma.size(); ++i) {
    const int a = before.luma[i];
    const int b = after.luma[i];
    if (std::abs(a - b) <= INK_TOLERANCE)
      continue;
    ++out.changed;
    const bool before_ink = std::abs(a - before_ground) > INK_TOLERANCE;
    const bool after_ink = std::abs(b - after_ground) > INK_TOLERANCE;
    if (!before_ink && after_ink)
      ++out.ink_gained;
    if (before_ink && !after_ink)
      ++out.ink_lost;
  }
  return out;
}

struct Reading {
  std::uint64_t event_to_ink_us = 0;
  std::uint64_t probe_us = 0;
  long frames = -1;
  int changed = 0;
  int ink_gained = 0;
  int ink_lost = 0;
  int required_ink = 0;
  int ink_before = 0;
  int ink_after = 0;
};

struct Watch {
  std::string label;
  Outcome outcome = Outcome::UIAppears;
  std::string target;
  Phase phase = Phase::AwaitingBaseline;
  Frame baseline;
  Frame previous;
  long previous_frame = -1;
  std::uint64_t event_at_us = 0;
  long event_frame = -1;
  long first_probe_frame = -1;
  bool outcome_seen = false;
  long outcome_frame = -1;
  bool ink_seen = false;
  std::optional<Reading> reading;
  std::string failure;
  bool reported = false;
};

inline std::uint64_t now_us() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

enum class InkDirection { Gained, Lost };

inline InkDirection ink_direction(Outcome outcome) {
  switch (outcome) {
  case Outcome::UIAppears:
  case Outcome::TextAppears:
  case Outcome::FocusGained:
  case Outcome::PressHeld:
  case Outcome::HoverHeld:
    return InkDirection::Gained;
  case Outcome::UIDisappears:
  case Outcome::TextDisappears:
  case Outcome::FocusLost:
    return InkDirection::Lost;
  }
  return InkDirection::Gained;
}

inline std::string_view ink_direction_name(Outcome outcome) {
  return ink_direction(outcome) == InkDirection::Gained ? "gained" : "lost";
}

inline int directional_ink(Outcome outcome, const Difference &delta) {
  return ink_direction(outcome) == InkDirection::Gained ? delta.ink_gained
                                                          : delta.ink_lost;
}

inline bool expects_present(Outcome outcome) {
  return ink_direction(outcome) == InkDirection::Gained;
}

inline std::string unresolved_reason(const Watch &watch) {
  if (watch.phase == Phase::Failed)
    return watch.failure;
  if (watch.phase == Phase::AwaitingBaseline)
    return "the pixel baseline was never presented";
  if (watch.phase == Phase::AwaitingEvent)
    return "no input event timestamp was recorded";
  if (!watch.ink_seen)
    return "no first ink was rendered";
  if (!watch.outcome_seen)
    return "first ink rendered but the required outcome did not";
  if (!watch.reading)
    return "the required outcome arrived with no ink of its own";
  return "the measurement did not settle";
}

// One live watch at a time. The project owns capture and the outcome
// predicate; this owns the association between an event and its ink.
class Probe {
public:
  const Watch *find(std::string_view label) const {
    for (const auto &watch : watches)
      if (watch.label == label)
        return &watch;
    return nullptr;
  }
  Watch *find(std::string_view label) {
    return const_cast<Watch *>(std::as_const(*this).find(label));
  }

  // Returns the refusal, or nothing when the watch armed.
  std::optional<std::string> arm(std::string label, Outcome outcome,
                                 std::string target, bool target_present) {
    if (find(label) != nullptr)
      return std::format("duplicate arm '{}'", label);
    if (active() != nullptr)
      return std::string("another latency arm is still active");
    if (target_present == expects_present(outcome))
      return std::format("'{}' is ALREADY {}", target,
                         target_present ? "present" : "absent");
    Watch watch;
    watch.label = std::move(label);
    watch.outcome = outcome;
    watch.target = std::move(target);
    watches.push_back(std::move(watch));
    return std::nullopt;
  }

  enum class EventResult { Ignored, Fired, Failed };

  EventResult event_queued(std::uint64_t timestamp_us = now_us()) {
    Watch *watch = active();
    if (watch == nullptr || watch->phase == Phase::Settled ||
        watch->phase == Phase::Failed)
      return EventResult::Ignored;
    if (watch->phase == Phase::AwaitingBaseline) {
      watch->phase = Phase::Failed;
      watch->failure = "input event arrived before the pixel baseline";
      return EventResult::Failed;
    }
    if (watch->phase != Phase::AwaitingEvent)
      return EventResult::Ignored;
    watch->event_at_us = timestamp_us;
    watch->event_frame = frames_presented;
    watch->phase = Phase::AwaitingInk;
    return EventResult::Fired;
  }

  bool awaiting_delivery() const {
    const Watch *watch = active();
    return watch != nullptr && watch->phase == Phase::AwaitingInk &&
           watch->first_probe_frame < 0;
  }

  void input_delivered(int effect_lag_frames = 0) {
    Watch *watch = active();
    if (watch != nullptr && watch->phase == Phase::AwaitingInk)
      watch->first_probe_frame =
          frames_presented + 1 + std::max(0, effect_lag_frames);
  }

  // True on every presented frame a watch lives through, since the frame
  // before the first candidate can't be read back after the fact.
  bool needs_probe() const {
    const Watch *watch = active();
    return watch != nullptr && (watch->phase == Phase::AwaitingBaseline ||
                                watch->phase == Phase::AwaitingEvent ||
                                (watch->phase == Phase::AwaitingInk &&
                                 !watch->reading));
  }

  template <typename OutcomeFn>
  void presented(std::optional<Frame> frame, std::uint64_t confirmed_at_us,
                 std::uint64_t probe_us, OutcomeFn &&outcome_reached) {
    ++frames_presented;
    Watch *watch = active();
    if (watch == nullptr || watch->phase == Phase::Settled ||
        watch->phase == Phase::Failed)
      return;

    if (watch->phase == Phase::AwaitingBaseline) {
      if (!frame || !frame->valid() || frame->flat() || frame->ink() < INK_FLOOR) {
        fail(*watch, "pixel baseline was unreadable");
        return;
      }
      adopt_basis(*watch, frame);
      watch->baseline = std::move(*frame);
      watch->phase = Phase::AwaitingEvent;
      return;
    }
    if (watch->phase == Phase::AwaitingEvent) {
      adopt_basis(*watch, frame);
      return;
    }

    if (outcome_reached(*watch)) {
      watch->outcome_seen = true;
      watch->outcome_frame = frames_presented;
    }
    if (watch->first_probe_frame < 0 || frames_presented < watch->first_probe_frame) {
      adopt_basis(*watch, frame);
      return;
    }
    if (!watch->reading) {
      if (!frame || !frame->valid() || frame->flat()) {
        fail(*watch, "first-ink pixel probe was unreadable");
        return;
      }
      // The basis is the immediately preceding frame, never the baseline:
      // a baseline difference carries every unrelated repaint forever.
      if (watch->previous_frame != frames_presented - 1) {
        fail(*watch, "the frame before the first-ink probe was never read");
        return;
      }
      const auto delta = difference(watch->previous, *frame);
      if (!delta) {
        fail(*watch, "first-ink pixel probe changed shape");
        return;
      }
      const int required = directional_ink(watch->outcome, *delta);
      const bool ink_now = required >= INK_FLOOR && frame->ink() >= INK_FLOOR;
      watch->ink_seen = watch->ink_seen || ink_now;
      if (ink_now && outcome_within_render_lag(*watch)) {
        Reading reading;
        reading.event_to_ink_us = confirmed_at_us > watch->event_at_us
                                      ? confirmed_at_us - watch->event_at_us
                                      : 0;
        reading.probe_us = probe_us;
        reading.frames = frames_presented - watch->event_frame;
        reading.changed = delta->changed;
        reading.ink_gained = delta->ink_gained;
        reading.ink_lost = delta->ink_lost;
        reading.required_ink = required;
        reading.ink_before = watch->baseline.ink();
        reading.ink_after = frame->ink();
        watch->reading = reading;
        watch->baseline = {};
        watch->previous = {};
        watch->previous_frame = -1;
      } else {
        adopt_basis(*watch, frame);
      }
    }

    if (watch->reading && watch->outcome_seen) {
      watch->phase = Phase::Settled;
      return;
    }
    if (frames_presented - watch->event_frame > DEADLINE_FRAMES)
      fail(*watch, watch->ink_seen
                       ? "first ink appeared but the required outcome did not"
                       : "the deadline passed without first ink");
  }

  template <typename OutcomeFn>
  void presented(std::optional<Frame> frame, OutcomeFn &&outcome_reached) {
    presented(std::move(frame), now_us(), 0,
              std::forward<OutcomeFn>(outcome_reached));
  }

  void mark_reported(Watch &watch) { watch.reported = true; }
  long presented_frames() const { return frames_presented; }
  void reset() {
    watches.clear();
    frames_presented = 0;
  }

private:
  std::vector<Watch> watches;
  long frames_presented = 0;

  Watch *active() {
    for (auto &watch : watches)
      if (!watch.reported)
        return &watch;
    return nullptr;
  }
  const Watch *active() const { return const_cast<Probe *>(this)->active(); }

  bool outcome_within_render_lag(const Watch &watch) const {
    return watch.outcome_frame >= 0 &&
           frames_presented - watch.outcome_frame <= RENDER_LAG_FRAMES;
  }
  void adopt_basis(Watch &watch, const std::optional<Frame> &frame) {
    if (!frame || !frame->valid())
      return;
    watch.previous = *frame;
    watch.previous_frame = frames_presented;
  }
  static void fail(Watch &watch, std::string message) {
    watch.phase = Phase::Failed;
    watch.failure = std::move(message);
    watch.baseline = {};
    watch.previous = {};
  }
};

} // namespace afterhours::latency
