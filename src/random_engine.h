#pragma once


#include <cmath>
#include <cstdint>
#include <cstddef>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <string_view>

#include "logging.h"
#include "singleton.h"

namespace afterhours {

struct RNGStream {
  RNGStream() : RNGStream(std::random_device{}()) {}
  explicit RNGStream(std::uint32_t new_seed) { set_seed(new_seed); }
  explicit RNGStream(const std::string &new_seed) { set_seed(new_seed); }

  void set_seed(const std::string &new_seed) {
    std::uint32_t hash = 2166136261u;
    for (char c : new_seed) {
      hash ^= static_cast<unsigned char>(c);
      hash *= 16777619u;
    }
    set_seed(hash);
  }
  void set_seed(std::uint32_t new_seed) {
    seed = new_seed;
    rng.seed(new_seed);
  }
  [[nodiscard]] std::uint32_t get_seed() const { return seed; }

  [[nodiscard]] std::uint32_t next_u32() { return rng(); }

  [[nodiscard]] int get_int(int a, int b) {
    if (a > b)
      log_error("RNGStream::get_int: inverted range [{}, {}] (a must be <= b)",
                a, b);
    const std::int64_t span = static_cast<std::int64_t>(b) -
                              static_cast<std::int64_t>(a) + 1;
    std::int64_t offset = 0;
    if (span == (std::int64_t{1} << 32)) {
      offset = static_cast<std::int64_t>(next_u32());
    } else {
      const std::uint32_t n = static_cast<std::uint32_t>(span);
      std::uint32_t draw = next_u32();
      std::uint64_t mixed = static_cast<std::uint64_t>(draw) * n;
      std::uint32_t low = static_cast<std::uint32_t>(mixed);
      if (low < n) {
        const std::uint32_t threshold =
            static_cast<std::uint32_t>(0u - n) % n;
        while (low < threshold) {
          draw = next_u32();
          mixed = static_cast<std::uint64_t>(draw) * n;
          low = static_cast<std::uint32_t>(mixed);
        }
      }
      offset = static_cast<std::int64_t>(
          static_cast<std::uint32_t>(mixed >> 32));
    }
    return static_cast<int>(static_cast<std::int64_t>(a) + offset);
  }
  [[nodiscard]] float get_float(float a, float b) {
    if (a > b)
      log_error(
          "RNGStream::get_float: inverted range [{}, {}) (a must be <= b)", a,
          b);
    const double unit =
        static_cast<double>(next_u32() >> 8) * (1.0 / 16777216.0);
    return static_cast<float>(std::fma(unit,
                                       static_cast<double>(b) -
                                           static_cast<double>(a),
                                       static_cast<double>(a)));
  }
  [[nodiscard]] bool get_bool() { return get_int(0, 1) == 1; }

  // Weighted index, or -1 when nothing has weight. One float draw, so a
  // seeded stream stays reproducible whatever the weights are.
  [[nodiscard]] int get_weighted_index(std::span<const double> weights) {
    double total = 0.0;
    for (double w : weights)
      if (w > 0.0) total += w;
    if (total <= 0.0) return -1;
    double pick = get_float(0.f, 1.f) * total;
    int chosen = -1;
    for (size_t i = 0; i < weights.size(); ++i) {
      if (weights[i] <= 0.0) continue;
      chosen = static_cast<int>(i);
      pick -= weights[i];
      if (pick <= 0.0) break;
    }
    return chosen;
  }

  // Random valid index into a sized container; -1 when empty.
  template <typename T> [[nodiscard]] int get_index(const T &container) {
    if (container.size() == 0)
      return -1;
    return get_int(0, static_cast<int>(container.size()) - 1);
  }

  [[nodiscard]] std::size_t operator()(std::size_t count) {
    return count == 0 ? 0
                      : static_cast<std::size_t>(
                            get_int(0, static_cast<int>(count) - 1));
  }

  [[nodiscard]] std::string save() const {
    std::ostringstream out;
    out << seed << ' ' << rng;
    return out.str();
  }

  [[nodiscard]] static std::optional<RNGStream> load(std::string_view text) {
    std::istringstream in{std::string(text)};
    RNGStream stream(0u);
    in >> stream.seed >> stream.rng;
    if (in.fail()) {
      log_warn("RNGStream::load: not a saved RNGStream");
      return std::nullopt;
    }
    return stream;
  }

  [[nodiscard]] std::mt19937 &engine() { return rng; }

private:
  std::uint32_t seed = 0;
  std::mt19937 rng;
};

// Seedable global RNG. Unseeded it uses a random_device seed (nondeterministic);
// call set_seed() with a run/level seed to get a reproducible sequence.
SINGLETON_FWD(RandomEngine)
struct RandomEngine {
  SINGLETON(RandomEngine)

  void set_seed(const std::string &new_seed) { rng.set_seed(new_seed); }
  void set_seed(std::uint32_t new_seed) { rng.set_seed(new_seed); }
  [[nodiscard]] std::uint32_t get_seed() const { return rng.get_seed(); }
  [[nodiscard]] std::uint32_t next_u32() { return rng.next_u32(); }
  [[nodiscard]] int get_int(int a, int b) { return rng.get_int(a, b); }
  [[nodiscard]] float get_float(float a, float b) {
    return rng.get_float(a, b);
  }
  [[nodiscard]] bool get_bool() { return rng.get_bool(); }
  template <typename T> [[nodiscard]] int get_index(const T &container) {
    return rng.get_index(container);
  }
  [[nodiscard]] std::mt19937 &engine() { return rng.engine(); }
  [[nodiscard]] RNGStream &stream() { return rng; }

private:
  RNGStream rng;
};

namespace random {

inline float hash01(int x, int y, std::uint32_t salt = 0) {
  std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u +
                    static_cast<std::uint32_t>(y) * 668265263u +
                    salt * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

inline float value_noise(float x, float y, std::uint32_t salt = 0) {
  const int xi = static_cast<int>(std::floor(x));
  const int yi = static_cast<int>(std::floor(y));
  const float xf = x - static_cast<float>(xi);
  const float yf = y - static_cast<float>(yi);
  const float u = xf * xf * (3.0f - 2.0f * xf);
  const float v = yf * yf * (3.0f - 2.0f * yf);
  const float lo = hash01(xi, yi, salt) + u * (hash01(xi + 1, yi, salt) - hash01(xi, yi, salt));
  const float hi = hash01(xi, yi + 1, salt) +
                   u * (hash01(xi + 1, yi + 1, salt) - hash01(xi, yi + 1, salt));
  return lo + v * (hi - lo);
}

} // namespace random

} // namespace afterhours
