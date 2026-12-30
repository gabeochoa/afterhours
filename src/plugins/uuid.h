#pragma once

// RFC 9562 UUIDs from std::random_device, never the gameplay RNG.
// V7 is monotonic per generator; same-ms order across processes is random.

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "../core/hash.h"
#include "../random_engine.h"

namespace afterhours {

struct UUID {
  std::array<std::uint8_t, 16> bytes{};

  [[nodiscard]] std::string to_string() const {
    const auto &b = bytes;
    return std::format("{:02x}{:02x}{:02x}{:02x}-{:02x}{:02x}-{:02x}{:02x}-"
                       "{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}",
                       b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8],
                       b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
  }

  [[nodiscard]] int version() const { return (bytes[6] >> 4) & 0xF; }

  [[nodiscard]] bool is_rfc9562() const {
    return (bytes[8] & 0xC0) == 0x80 && version() != 0;
  }

  [[nodiscard]] bool is_nil() const { return bytes == std::array<std::uint8_t, 16>{}; }

  // Can run ahead of the wall clock by whatever a backwards clock borrowed.
  [[nodiscard]] std::optional<std::int64_t> timestamp_ms() const {
    if (version() != 7)
      return std::nullopt;
    std::int64_t ms = 0;
    for (std::uint8_t b : std::span(bytes).first(6))
      ms = (ms << 8) | b;
    return ms;
  }

  // Canonical hyphenated only; any version parses, nil included.
  [[nodiscard]] static std::optional<UUID> parse(std::string_view text) {
    if (text.size() != 36 ||
        !std::ranges::all_of(std::array{8, 13, 18, 23},
                             [&](int i) { return text[i] == '-'; }))
      return std::nullopt;
    std::string hex(text);
    std::erase(hex, '-');
    if (hex.size() != 32)
      return std::nullopt;
    UUID out{};
    for (std::size_t i = 0; i < out.bytes.size(); i++) {
      const char *at = hex.data() + 2 * i;
      const auto parsed = std::from_chars(at, at + 2, out.bytes[i], 16);
      if (parsed.ec != std::errc{} || parsed.ptr != at + 2)
        return std::nullopt;
    }
    return out;
  }

  // Byte order sorts as to_string() does.
  auto operator<=>(const UUID &) const = default;
  bool operator==(const UUID &) const = default;
};

namespace uuid {

// Thread-safe.
class Generator {
public:
  using Clock = std::function<std::int64_t()>; // unix milliseconds

  static std::int64_t system_now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch())
        .count();
  }

  Generator() = default;
  Generator(std::uint64_t seed, Clock clock)
      : clock_(clock ? std::move(clock) : Clock{&system_now_ms}) {
    init_seeded(seed);
  }

  Generator(const Generator &) = delete;
  Generator &operator=(const Generator &) = delete;

  // Also forgets the v7 high-water mark a seeded future clock left.
  void init() {
    std::lock_guard<std::mutex> lock(mutex_);
    seeded_.reset();
    last_v7_ms_ = -1;
    v7_counter_ = 0;
  }

  // Tests only; v7 also needs an injected clock to reproduce.
  void init_seeded(std::uint64_t seed) {
    std::lock_guard<std::mutex> lock(mutex_);
    // A private RNGStream, never the global gameplay engine. Its string
    // seed keeps every digit of a uint64 seed in play.
    seeded_.emplace(std::to_string(seed));
    last_v7_ms_ = -1;
    v7_counter_ = 0;
  }

  UUID generate_v4() {
    std::lock_guard<std::mutex> lock(mutex_);
    UUID u{};
    fill_random_locked(u.bytes);
    return stamp(u, 4);
  }

  UUID generate_v7() {
    std::lock_guard<std::mutex> lock(mutex_);
    // Clamp to 48 bits: a pre-epoch clock must not sign-extend.
    constexpr std::int64_t MAX_MS = (std::int64_t{1} << 48) - 1;
    std::int64_t ms = std::clamp<std::int64_t>(clock_(), 0, MAX_MS);

    if (ms > last_v7_ms_) {
      v7_counter_ = next_random_locked() & 0xFFF;
    } else {
      ms = last_v7_ms_;
      if (++v7_counter_ > 0xFFF) {
        ms = std::min(ms + 1, MAX_MS);
        v7_counter_ = 0;
      }
    }
    last_v7_ms_ = ms;

    UUID u{};
    for (int i = 0; i < 6; i++)
      u.bytes[static_cast<std::size_t>(i)] =
          static_cast<std::uint8_t>(ms >> (40 - 8 * i));
    u.bytes[6] = static_cast<std::uint8_t>((v7_counter_ >> 8) & 0xF);
    u.bytes[7] = static_cast<std::uint8_t>(v7_counter_ & 0xFF);
    fill_random_locked(std::span(u.bytes).last(8));
    return stamp(u, 7);
  }

private:
  static UUID stamp(UUID u, int version) {
    u.bytes[6] =
        static_cast<std::uint8_t>((u.bytes[6] & 0x0F) | (version << 4));
    u.bytes[8] = static_cast<std::uint8_t>((u.bytes[8] & 0x3F) | 0x80);
    return u;
  }

  std::uint32_t next_random_locked() {
    if (seeded_)
      return seeded_->next_u32();
    if (!device_)
      device_.emplace();
    return static_cast<std::uint32_t>((*device_)());
  }

  void fill_random_locked(std::span<std::uint8_t> out) {
    for (std::size_t i = 0; i < out.size(); i += 4) {
      const std::uint32_t word = next_random_locked();
      for (std::size_t j = 0; j < std::min<std::size_t>(4, out.size() - i); j++)
        out[i + j] = static_cast<std::uint8_t>(word >> (24 - 8 * j));
    }
  }

  Clock clock_ = &system_now_ms;
  std::mutex mutex_;
  std::optional<RNGStream> seeded_;
  std::optional<std::random_device> device_;
  std::int64_t last_v7_ms_ = -1;
  std::uint32_t v7_counter_ = 0;
};

inline Generator &default_generator() {
  static Generator generator;
  return generator;
}

inline void init() { default_generator().init(); }
inline void init_seeded(std::uint64_t seed) {
  default_generator().init_seeded(seed);
}
inline UUID generate_v4() { return default_generator().generate_v4(); }
inline UUID generate_v7() { return default_generator().generate_v7(); }

}

}

template <> struct std::hash<afterhours::UUID> {
  std::size_t operator()(const afterhours::UUID &u) const noexcept {
    return static_cast<std::size_t>(afterhours::core_hash(u.bytes));
  }
};
