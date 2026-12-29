#pragma once

// Seeded scalar noise for simulation code (plant G7).
//
// Value noise already existed in random_engine.h, which nobody found
// because nothing gathered it: Replant hand-rolled a two-octave field
// over splitmix64, and the only Perlin in the tree allocated an Image.
// This header is the one place, and it's backend-free, so world
// generation doesn't drag graphics into a simulation translation unit.
//
// Every field comes from random::hash01, an integer hash of the lattice
// point and the seed. There's no std:: distribution and no global state,
// so a seed means the same world on every run and every platform, up to
// the last bit of float rounding. Coordinates are in lattice units:
// noise(x / 64.f, y / 64.f) puts one feature about every 64 tiles.
//
// Ranges, since callers threshold on them:
//   value    [0, 1]    lattice values are hash01, so corners are peaks
//   perlin   [-1, 1]   zero at every lattice point
//   simplex  [-1, 1]   no axis-aligned lattice to see
//   fbm      the base field's range, because octaves are normalised by
//            their total amplitude instead of growing with the count
// All four are continuous everywhere, including across lattice cells
// and through negative coordinates. Non-finite or absurd coordinates
// answer 0 rather than casting them to an int and finding out.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "random_engine.h"

namespace afterhours::noise {

namespace detail {

inline bool usable(float x, float y) {
  return std::isfinite(x) && std::isfinite(y) && std::abs(x) < 1.0e9f &&
         std::abs(y) < 1.0e9f;
}

// Eight unit gradients: the axes and the diagonals.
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
inline float lerp(float a, float b, float t) { return a + t * (b - a); }

} // namespace detail

// The field that already existed, under the name people look for. Same
// bytes as random::value_noise, so a world generated with one matches.
inline float value(float x, float y, std::uint32_t seed = 0) {
  if (!detail::usable(x, y)) return 0.f;
  return random::value_noise(x, y, seed);
}

// Classic gradient noise. Zero at lattice points is why it looks like
// terrain instead of like a blurred checkerboard.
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
  const float n = detail::lerp(
      detail::lerp(corner(0, 0), corner(1, 0), u),
      detail::lerp(corner(0, 1), corner(1, 1), u), v);
  return std::clamp(n * 1.41421356f, -1.f, 1.f);
}

// Simplex noise over the same hash. Pick it when Perlin's square lattice
// shows through, which it tends to at low octave counts.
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

// Fractal Brownian motion: the same field summed at rising frequency
// and falling amplitude. Each octave gets its own seed, so octaves
// don't line up with each other, and the sum is divided by the total
// amplitude, so adding an octave adds detail instead of brightness.
// Zero or fewer octaves is 0, not a crash or a silent one.
inline float fbm(float x, float y, std::uint32_t seed = 0, int octaves = 4,
                 float lacunarity = 2.f, float gain = 0.5f,
                 Kind kind = Kind::Perlin) {
  if (octaves <= 0 || !detail::usable(x, y)) return 0.f;
  float sum = 0.f, amplitude = 1.f, total = 0.f, frequency = 1.f;
  for (int octave = 0; octave < octaves; ++octave) {
    // A large odd step, so consecutive octaves hash unrelated lattice
    // points even when the caller's seeds are consecutive too.
    const std::uint32_t octave_seed =
        seed + static_cast<std::uint32_t>(octave) * 2654435761u;
    sum += amplitude * sample(kind, x * frequency, y * frequency, octave_seed);
    total += amplitude;
    amplitude *= gain;
    frequency *= lacunarity;
  }
  return total > 0.f ? sum / total : 0.f;
}

// A seed you can carry around, which is what world generation actually
// wants. Copyable, no state beyond the seed, safe to call from anywhere.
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
  // fBm mapped to [0, 1] for heightmaps, where negative heights are
  // rarely what anyone meant.
  [[nodiscard]] float height(float x, float y, int octaves = 4) const {
    return std::clamp(fbm(x, y, octaves) * 0.5f + 0.5f, 0.f, 1.f);
  }
};

} // namespace afterhours::noise
