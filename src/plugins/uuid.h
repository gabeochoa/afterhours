#pragma once

// UUIDs (RFC 9562), never from the gameplay RNG: ids must not be predictable
// from a run seed or move a replay's sequence. Default bits are
// std::random_device per id (a syscall; fine for ids, wrong for particles);
// init_seeded is tests only. V7 clamps its timestamp and counters within a
// millisecond, borrowing the next on exhaustion, so one generator never goes
// backwards. Across processes, same-millisecond order is random.

#include <array>
#include <chrono>
#include <compare>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>

namespace afterhours {

struct UUID {
  std::array<std::uint8_t, 16> bytes{};

  [[nodiscard]] std::string to_string() const {
    char buf[37];
    std::snprintf(
        buf, sizeof(buf),
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6],
        bytes[7], bytes[8], bytes[9], bytes[10], bytes[11], bytes[12],
        bytes[13], bytes[14], bytes[15]);
    return std::string(buf);
  }

  [[nodiscard]] int version() const { return (bytes[6] >> 4) & 0xF; }

  // Nil is not RFC 9562, so no id yet stays distinguishable.
  [[nodiscard]] bool is_rfc9562() const {
    return (bytes[8] & 0xC0) == 0x80 && version() != 0;
  }

  [[nodiscard]] bool is_nil() const { return bytes == std::array<std::uint8_t, 16>{}; }

  // Can run ahead of the wall clock by whatever a backwards clock borrowed.
  [[nodiscard]] std::optional<std::int64_t> timestamp_ms() const {
    if (version() != 7)
      return std::nullopt;
    std::int64_t ms = 0;
    for (int i = 0; i < 6; i++)
      ms = (ms << 8) | bytes[i];
    return ms;
  }

  // Canonical hyphenated only; any version parses, nil included.
  [[nodiscard]] static std::optional<UUID> parse(std::string_view text) {
    if (text.size() != 36)
      return std::nullopt;
    auto hex_val = [](char c) -> int {
      if (c >= '0' && c <= '9')
        return c - '0';
      if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
      if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
      return -1;
    };
    UUID out{};
    int byte_idx = 0;
    for (std::size_t i = 0; i < text.size();) {
      if (i == 8 || i == 13 || i == 18 || i == 23) {
        if (text[i] != '-')
          return std::nullopt;
        i++;
        continue;
      }
      const int hi = hex_val(text[i]);
      const int lo = hex_val(text[i + 1]);
      if (hi < 0 || lo < 0)
        return std::nullopt;
      out.bytes[static_cast<std::size_t>(byte_idx++)] =
          static_cast<std::uint8_t>((hi << 4) | lo);
      i += 2;
    }
    return out;
  }

  // Byte order sorts as to_string() does.
  auto operator<=>(const UUID &) const = default;
  bool operator==(const UUID &) const = default;
};

namespace uuid {

// Thread-safe; construct your own for a fixed clock or seed.
class Generator {
public:
  using Clock = std::function<std::int64_t()>; // unix milliseconds

  static std::int64_t system_now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch())
        .count();
  }

  Generator() : Generator(Clock{&system_now_ms}) {}
  explicit Generator(Clock clock)
      : clock_(clock ? std::move(clock) : Clock{&system_now_ms}) {}

  // An empty clock becomes the system one.
  Generator(std::uint64_t seed, Clock clock)
      : clock_(clock ? std::move(clock) : Clock{&system_now_ms}) {
    init_seeded(seed);
  }
  explicit Generator(std::uint64_t seed) : Generator(seed, Clock{}) {}

  Generator(const Generator &) = delete;
  Generator &operator=(const Generator &) = delete;

  // Also forgets the v7 high-water mark a seeded future clock left.
  void init() {
    std::lock_guard<std::mutex> lock(mutex_);
    seeded_.reset();
    last_v7_ms_ = -1;
    v7_counter_ = 0;
  }

  // V7 still needs an injected clock to reproduce across runs.
  void init_seeded(std::uint64_t seed) {
    std::lock_guard<std::mutex> lock(mutex_);
    seeded_.emplace(seed);
    last_v7_ms_ = -1;
    v7_counter_ = 0;
  }

  [[nodiscard]] bool deterministic() {
    std::lock_guard<std::mutex> lock(mutex_);
    return seeded_.has_value();
  }

  UUID generate_v4() {
    std::lock_guard<std::mutex> lock(mutex_);
    UUID u{};
    fill_random_locked(u.bytes.data(), u.bytes.size());
    u.bytes[6] = static_cast<std::uint8_t>((u.bytes[6] & 0x0F) | 0x40);
    u.bytes[8] = static_cast<std::uint8_t>((u.bytes[8] & 0x3F) | 0x80);
    return u;
  }

  UUID generate_v7() {
    std::lock_guard<std::mutex> lock(mutex_);
    // Clamp to 48 bits: a pre-epoch clock must not sign-extend.
    constexpr std::int64_t kMaxMs = (std::int64_t{1} << 48) - 1;
    std::int64_t ms = clock_();
    if (ms < 0)
      ms = 0;
    if (ms > kMaxMs)
      ms = kMaxMs;

    if (ms > last_v7_ms_) {
      // Random counter start, so processes do not interleave as one stream.
      std::uint8_t two[2];
      fill_random_locked(two, sizeof(two));
      v7_counter_ = static_cast<std::uint32_t>(
          ((two[0] & 0x0F) << 8) | two[1]);
    } else {
      ms = last_v7_ms_;
      if (++v7_counter_ > 0xFFF) {
        if (ms < kMaxMs)
          ms += 1;
        v7_counter_ = 0;
      }
    }
    last_v7_ms_ = ms;

    UUID u{};
    for (int i = 0; i < 6; i++)
      u.bytes[static_cast<std::size_t>(i)] =
          static_cast<std::uint8_t>(ms >> (40 - 8 * i));
    u.bytes[6] =
        static_cast<std::uint8_t>(0x70 | ((v7_counter_ >> 8) & 0xF));
    u.bytes[7] = static_cast<std::uint8_t>(v7_counter_ & 0xFF);
    fill_random_locked(u.bytes.data() + 8, 8);
    u.bytes[8] = static_cast<std::uint8_t>((u.bytes[8] & 0x3F) | 0x80);
    return u;
  }

private:
  void fill_random_locked(std::uint8_t *out, std::size_t count) {
    // random_device's width is not promised; take each draw's whole bytes.
    auto fill = [&](auto &engine) {
      constexpr int kBytes = static_cast<int>(sizeof(decltype(engine()) ));
      for (std::size_t i = 0; i < count;) {
        const auto word = engine();
        for (int b = 0; b < kBytes && i < count; b++, i++)
          out[i] = static_cast<std::uint8_t>(word >> (8 * (kBytes - 1 - b)));
      }
    };
    if (seeded_)
      fill(*seeded_);
    else {
      if (!device_)
        device_.emplace();
      fill(*device_);
    }
  }

  Clock clock_;
  std::mutex mutex_;
  std::optional<std::mt19937_64> seeded_;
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
[[nodiscard]] inline bool deterministic() {
  return default_generator().deterministic();
}
inline UUID generate_v4() { return default_generator().generate_v4(); }
inline UUID generate_v7() { return default_generator().generate_v7(); }

}

}

template <> struct std::hash<afterhours::UUID> {
  std::size_t operator()(const afterhours::UUID &u) const noexcept {
    std::uint64_t lo = 0, hi = 0;
    for (int i = 0; i < 8; i++)
      lo = (lo << 8) | u.bytes[static_cast<std::size_t>(i)];
    for (int i = 8; i < 16; i++)
      hi = (hi << 8) | u.bytes[static_cast<std::size_t>(i)];
    return std::hash<std::uint64_t>{}(
        lo ^ (hi + 0x9E3779B97F4A7C15ULL + (lo << 6) + (lo >> 2)));
  }
};
