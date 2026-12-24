#pragma once

// UUIDs (RFC 9562) for ids that must be unique across installs and runs.
//
//   UUID id = uuid::generate_v4();       // random
//   UUID ordered = uuid::generate_v7();  // time-ordered, monotonic here
//   std::string s = id.to_string();      // canonical lowercase
//   auto parsed = UUID::parse(s);        // std::optional<UUID>
//   uuid::init_seeded(12345);            // reproducible random bits, tests
//
// `RandomEngine` (src/random_engine.h) is the wrong tool for this: it's a
// seedable gameplay RNG, a run seed makes every id in the run predictable,
// and consuming draws for ids also moves the gameplay sequence a replay is
// trying to reproduce. This header therefore keeps its own generator and
// never touches the gameplay stream.
//
// Where the random bits come from, since it matters:
//
//   * default: std::random_device, read for every id. The libc++,
//     libstdc++ and MSVC implementations all draw that from the OS CSPRNG
//     (getentropy / getrandom / BCryptGenRandom underneath). It's not an
//     mt19937 seeded once at startup, so there's no 32-bit seed to brute
//     force back into the whole sequence of install ids. The trade is that
//     a draw is a syscall, which is fine for ids and wrong for particles.
//   * init_seeded(seed): std::mt19937_64 with that seed, so a test gets
//     the same bits every run. Predictable on purpose -- tests only.
//
// v7 monotonicity: the timestamp is clamped to at least the last one this
// generator issued, and same-millisecond ids increment the 12-bit rand_a
// field as a counter (RFC 9562 section 6.2, method 1). So ids from one
// generator sort in creation order even if the wall clock steps backwards,
// and exhausting the counter borrows the next millisecond instead of
// wrapping into a duplicate. A clock that stays behind keeps issuing ids
// stamped with the borrowed time until real time catches up; that's the
// price of never going backwards, and it's why the clamp isn't optional.
// Across processes there's no such promise: two generators in the same
// millisecond order by their random counters.
//
// The donor was mailboy's src/plugins/uuid_plugin.h, which carried the v7
// counter logic and has been minting its install/session ids in production.
// What changed on the way in: entropy no longer seeds an mt19937_64, the
// ECS singleton and its generated-id counter are gone (this owns no systems
// and ticks nothing, so per PLUGIN_API.md it's a plain header), and the
// generator is a value you can construct with your own clock, which is the
// only way to test a backwards clock without patching the OS one.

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

  // RFC 9562 variant bits: 0b10xx in the top of byte 8. Nil isn't one of
  // these, which is how "no id yet" stays distinguishable from a real id.
  [[nodiscard]] bool is_rfc9562() const {
    return (bytes[8] & 0xC0) == 0x80 && version() != 0;
  }

  [[nodiscard]] bool is_nil() const {
    for (std::uint8_t b : bytes)
      if (b != 0)
        return false;
    return true;
  }

  // The embedded unix-ms timestamp of a v7 id; nullopt for other versions.
  // It can run ahead of the wall clock by however much a backwards clock or
  // an exhausted counter borrowed, so don't treat it as "when this happened"
  // to better than a few seconds.
  [[nodiscard]] std::optional<std::int64_t> timestamp_ms() const {
    if (version() != 7)
      return std::nullopt;
    std::int64_t ms = 0;
    for (int i = 0; i < 6; i++)
      ms = (ms << 8) | bytes[i];
    return ms;
  }

  // Canonical 36-character hyphenated form only, either hex case. Braces,
  // urn:uuid:, the 32-character run-together form and surrounding whitespace
  // are all rejected rather than guessed at: ids this library wrote are
  // canonical, and a lenient parser turns a corrupted save file into a
  // plausible-looking id nobody minted. Any version parses, nil included --
  // check is_rfc9562() if you need one of ours.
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
    if (byte_idx != 16)
      return std::nullopt;
    return out;
  }

  // Byte order, which for v7 is also creation order within a generator and
  // sorts the same way to_string() does.
  auto operator<=>(const UUID &) const = default;
  bool operator==(const UUID &) const = default;
};

namespace uuid {

// One generator's worth of state: the entropy source plus what v7 needs to
// never go backwards. Construct your own when a test needs a fixed clock or
// a seed that shouldn't disturb the process-wide one; the free functions
// below share a single generator. Thread-safe either way.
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

  // An empty clock would throw on the first v7, so it becomes the system one.
  Generator(std::uint64_t seed, Clock clock)
      : clock_(clock ? std::move(clock) : Clock{&system_now_ms}) {
    init_seeded(seed);
  }
  explicit Generator(std::uint64_t seed) : Generator(seed, Clock{}) {}

  Generator(const Generator &) = delete;
  Generator &operator=(const Generator &) = delete;

  // Back to OS entropy. Also forgets the v7 high-water mark: a test that
  // seeded and ran the clock into the future shouldn't leave production ids
  // stamped with that future.
  void init() {
    std::lock_guard<std::mutex> lock(mutex_);
    seeded_.reset();
    last_v7_ms_ = -1;
    v7_counter_ = 0;
  }

  // Reproducible random bits. The clock still says what it says, so v7 ids
  // differ between runs unless you injected a clock too.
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
    // 48 bits of milliseconds: 1970 to roughly 10889. A clock set before the
    // epoch (a dead CMOS battery reports 1970 or worse) would otherwise
    // sign-extend into the top bytes and sort after everything.
    constexpr std::int64_t kMaxMs = (std::int64_t{1} << 48) - 1;
    std::int64_t ms = clock_();
    if (ms < 0)
      ms = 0;
    if (ms > kMaxMs)
      ms = kMaxMs;

    if (ms > last_v7_ms_) {
      // Random counter start, so two processes minting in the same
      // millisecond don't both hand out counter 0, 1, 2... and interleave
      // as if they were one ordered stream.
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
    if (seeded_) {
      for (std::size_t i = 0; i < count;) {
        std::uint64_t word = (*seeded_)();
        for (int b = 0; b < 8 && i < count; b++, i++)
          out[i] = static_cast<std::uint8_t>(word >> (56 - 8 * b));
      }
      return;
    }
    if (!device_)
      device_.emplace();
    // result_type is at least 32 bits but the standard doesn't promise its
    // width, so take however many whole bytes each draw actually carries.
    using Result = std::random_device::result_type;
    constexpr int kBytes = static_cast<int>(sizeof(Result));
    for (std::size_t i = 0; i < count;) {
      const Result word = (*device_)();
      for (int b = 0; b < kBytes && i < count; b++, i++)
        out[i] = static_cast<std::uint8_t>(word >> (8 * (kBytes - 1 - b)));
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

} // namespace uuid

} // namespace afterhours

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
