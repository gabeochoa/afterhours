#pragma once

#include <cstdint>
#include <atomic>

namespace afterhours::input_activity {

// Non-consuming: bits=edges/queues, held=levels.

enum class Bits : std::uint32_t {
  None = 0,
  Pointer = 1u << 0,
  Key = 1u << 1,
  Text = 1u << 2,
  Wheel = 1u << 3,
  Window = 1u << 4,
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
}

inline std::uint64_t generation() {
  return detail::generation_counter.load(std::memory_order_relaxed);
}

inline void note(Bits bits) {
  if (!any(bits))
    return;
  detail::generation_counter.fetch_add(1, std::memory_order_relaxed);
}

}
