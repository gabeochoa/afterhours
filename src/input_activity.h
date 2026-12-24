#pragma once

#include <cstdint>
#include <atomic>

namespace afterhours::input_activity {

// Pending input, non-consuming. Bits=edges/queues, held=levels
// (different cadences); generation moves per event.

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
  bool held = false;
  std::uint64_t generation = 0;

  [[nodiscard]] bool any() const { return input_activity::any(bits); }
  [[nodiscard]] bool contains(Bits flag) const {
    return input_activity::contains(bits, flag);
  }
  [[nodiscard]] bool wants_frame() const { return any() || held; }

  void merge(const Snapshot &other) {
    bits |= other.bits;
    held = held || other.held;
    if (other.generation > generation)
      generation = other.generation;
  }
};

namespace detail {
inline std::atomic<std::uint64_t> generation_counter = 0;
} // namespace detail

inline std::uint64_t generation() {
  return detail::generation_counter.load(std::memory_order_relaxed);
}

// Bits read from state, not latched here: no boundary clearing.
inline void note(Bits bits) {
  if (!any(bits))
    return;
  detail::generation_counter.fetch_add(1, std::memory_order_relaxed);
}

} // namespace afterhours::input_activity
