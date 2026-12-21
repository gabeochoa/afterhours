#pragma once

#include <cstdint>
#include <mutex>

namespace afterhours::input_activity {

// What has happened since the last frame took the input, for a host deciding
// whether to run one.
//
// The collector's input::input_activity() cannot answer that: it reports the
// last frame the collector collected, mapped actions only, so by the time it
// says a key was pressed the frame it was pressed in has already run. The
// backend state could answer, but it was private, per-key, and the character
// queue could not be looked at without consuming it -- which is why a consumer
// read metal_detail::InputState from its own host translation unit and reduced
// it to two bits by hand.
//
// input::pending_activity() is that reduction, public and non-consuming:
// sampling it twice gives the same answer, the characters are still there for
// the field that reads them, and the wheel delta is still whole. Bits are
// edges and queues, not levels. A key held down is `held`, apart from the
// bits, because the two want different cadences -- an edge draws now, a held
// key draws at the cap -- and a snapshot that folded them together would run
// a UI at panel rate for as long as somebody rested on Command.

enum class Bits : std::uint32_t {
  None = 0,
  Pointer = 1u << 0, // moved, or a button went down or up
  Key = 1u << 1,     // a key went down, up, repeated, or is queued
  Text = 1u << 2,    // characters are waiting to be read
  Wheel = 1u << 3,   // a wheel or trackpad delta is waiting
  Window = 1u << 4,  // window events are waiting to be taken
};

constexpr Bits operator|(Bits a, Bits b) {
  return static_cast<Bits>(static_cast<std::uint32_t>(a) |
                           static_cast<std::uint32_t>(b));
}
constexpr Bits operator&(Bits a, Bits b) {
  return static_cast<Bits>(static_cast<std::uint32_t>(a) &
                           static_cast<std::uint32_t>(b));
}
constexpr Bits &operator|=(Bits &a, Bits b) {
  a = a | b;
  return a;
}
constexpr bool any(Bits bits) { return bits != Bits::None; }
constexpr bool contains(Bits bits, Bits flag) {
  return (bits & flag) != Bits::None;
}

struct Snapshot {
  Bits bits = Bits::None;
  // A key or button is down right now. Not an edge: see above.
  bool held = false;
  // Bumped by every event a backend, the window queue or the e2e injector
  // records, so a host can tell a second key press from the first one still
  // pending. Compare it with the last one sampled; the value itself means
  // nothing.
  std::uint64_t generation = 0;

  [[nodiscard]] bool any() const { return input_activity::any(bits); }
  [[nodiscard]] bool contains(Bits flag) const {
    return input_activity::contains(bits, flag);
  }
  // Something a frame would see, held input included.
  [[nodiscard]] bool wants_frame() const { return any() || held; }

  void merge(const Snapshot &other) {
    bits |= other.bits;
    held = held || other.held;
    if (other.generation > generation)
      generation = other.generation;
  }
};

namespace detail {
inline std::mutex &mutex() {
  static std::mutex m;
  return m;
}
inline std::uint64_t &generation_ref() {
  static std::uint64_t g = 0;
  return g;
}
} // namespace detail

inline std::uint64_t generation() {
  std::lock_guard lock(detail::mutex());
  return detail::generation_ref();
}

// Backends and the injector record an event here. The bits in a snapshot are
// read from the state that event left behind rather than latched here, so
// nothing has to be cleared in step with three different frame boundaries and
// a queue somebody drained stops reporting itself.
inline void note(Bits bits) {
  if (!any(bits))
    return;
  std::lock_guard lock(detail::mutex());
  detail::generation_ref()++;
}

} // namespace afterhours::input_activity
