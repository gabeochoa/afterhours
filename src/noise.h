#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "random_engine.h"

// Lattice units; value [0,1], perlin/simplex [-1,1], bad coords 0.
namespace afterhours::noise {

namespace detail {

inline bool usable(float x, float y) {
  return std::isfinite(x) && std::isfinite(y) && std::abs(x) < 1.0e9f &&
         std::abs(y) < 1.0e9f;
}

inline void gradient(int x, int y, std::uint32_t seed, float &gx, float &gy) {
  static constexpr float gradients[8][2] = {
      {1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f},
      {0.70710678f, 0.70710678f}, {-0.70710678f, 0.70710678f},
      {0.70710678f, -0.70710678f}, {-0.70710678f, -0.70710678f}};
  const int at = std::min(7, static_cast<int>(random::hash01(x, y, seed) * 8.f));
  gx = gradients[at][0];
  gy = gradients[at][1];
}

inline float fade(float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }

} // namespace detail

inline float value(float x, float y, std::uint32_t seed = 0) {
  if (!detail::usable(x, y)) return 0.f;
  return random::value_noise(x, y, seed);
}

inline float perlin(float x, float y, std::uint32_t seed = 0) {
  if (!detail::usable(x, y)) return 0.f;
  const int xi = static_cast<int>(std::floor(x));
  const int yi = static_cast<int>(std::floor(y));
  const float xf = x - static_cast<float>(xi);
  const float yf = y - static_cast<float>(yi);
  const auto corner = [&](int dx, int dy) {
    float gx = 0, gy = 0;
    detail::gradient(xi + dx, yi + dy, seed, gx, gy);
    return gx * (xf - static_cast<float>(dx)) +
           gy * (yf - static_cast<float>(dy));
  };
  const float u = detail::fade(xf);
  const float v = detail::fade(yf);
  const float n = std::lerp(
      std::lerp(corner(0, 0), corner(1, 0), u),
      std::lerp(corner(0, 1), corner(1, 1), u), v);
  return std::clamp(n * 1.41421356f, -1.f, 1.f);
}

inline float simplex(float x, float y, std::uint32_t seed = 0) {
  if (!detail::usable(x, y)) return 0.f;
  constexpr float f2 = 0.36602540378f;  // (sqrt(3) - 1) / 2
  constexpr float g2 = 0.21132486541f;  // (3 - sqrt(3)) / 6
  const float skew = (x + y) * f2;
  const int i = static_cast<int>(std::floor(x + skew));
  const int j = static_cast<int>(std::floor(y + skew));
  const float unskew = static_cast<float>(i + j) * g2;
  const float x0 = x - (static_cast<float>(i) - unskew);
  const float y0 = y - (static_cast<float>(j) - unskew);
  const int i1 = x0 > y0 ? 1 : 0;
  const int j1 = x0 > y0 ? 0 : 1;
  const auto corner = [&](int di, int dj, float dx, float dy) {
    float falloff = 0.5f - dx * dx - dy * dy;
    if (falloff <= 0.f) return 0.f;
    float gx = 0, gy = 0;
    detail::gradient(i + di, j + dj, seed, gx, gy);
    falloff *= falloff;
    return falloff * falloff * (gx * dx + gy * dy);
  };
  const float n = corner(0, 0, x0, y0) +
                  corner(i1, j1, x0 - static_cast<float>(i1) + g2,
                         y0 - static_cast<float>(j1) + g2) +
                  corner(1, 1, x0 - 1.f + 2.f * g2, y0 - 1.f + 2.f * g2);
  return std::clamp(n * 99.f, -1.f, 1.f);
}

enum struct Kind { Value, Perlin, Simplex };

inline float sample(Kind kind, float x, float y, std::uint32_t seed = 0) {
  switch (kind) {
  case Kind::Value: return value(x, y, seed);
  case Kind::Perlin: return perlin(x, y, seed);
  case Kind::Simplex: return simplex(x, y, seed);
  }
  return 0.f;
}

inline float fbm(float x, float y, std::uint32_t seed = 0, int octaves = 4,
                 float lacunarity = 2.f, float gain = 0.5f,
                 Kind kind = Kind::Perlin) {
  if (octaves <= 0 || !detail::usable(x, y)) return 0.f;
  float sum = 0.f, amplitude = 1.f, total = 0.f, frequency = 1.f;
  for (int octave = 0; octave < octaves; ++octave) {
    const std::uint32_t octave_seed =
        seed + static_cast<std::uint32_t>(octave) * 2654435761u;
    sum += amplitude * sample(kind, x * frequency, y * frequency, octave_seed);
    total += amplitude;
    amplitude *= gain;
    frequency *= lacunarity;
  }
  return total > 0.f ? sum / total : 0.f;
}

struct Noise {
  std::uint32_t seed = 0;

  [[nodiscard]] float value(float x, float y) const {
    return noise::value(x, y, seed);
  }
  [[nodiscard]] float perlin(float x, float y) const {
    return noise::perlin(x, y, seed);
  }
  [[nodiscard]] float simplex(float x, float y) const {
    return noise::simplex(x, y, seed);
  }
  [[nodiscard]] float fbm(float x, float y, int octaves = 4,
                          float lacunarity = 2.f, float gain = 0.5f,
                          Kind kind = Kind::Perlin) const {
    return noise::fbm(x, y, seed, octaves, lacunarity, gain, kind);
  }
  [[nodiscard]] float height(float x, float y, int octaves = 4) const {
    return std::clamp(fbm(x, y, octaves) * 0.5f + 0.5f, 0.f, 1.f);
  }
};

} // namespace afterhours::noise
