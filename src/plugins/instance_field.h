#pragma once

// Chunked instanced fields (grass/props) without drawing.
//
// scatter_field scatters on a flat plane: every instance lands at
// y = min.y, and max.y is ignored (the box's y span is not sampled). For
// terrain, set pos.y from your heightfield after scattering. Inverted
// ranges (min > max on x/z, or scale_min > scale_max) are swapped once up
// front, so they scatter exactly like the ordered range; a non-finite
// endpoint returns no instances instead of NaN transforms.
//
// InstanceField::build partitions transforms into XZ chunks sorted by
// (z, x). LOD distance is XZ distance to the chunk's AABB (0 inside the
// chunk), so standing in a chunk's corner is distance 0, not the distance
// to its centre, and camera height never pops chunks. Each chunk carries a
// Lod (lod.h) fed with {full, reduced} and bands.margin, so a camera
// hovering on a band edge holds its current band instead of flip-flopping
// the reduced subset. The first query after build seeds each chunk from
// the plain bands; reset_lod_hysteresis() reseeds. That state mutates on
// query, so concurrent selected() calls on one field are not thread-safe.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>
#include <utility>
#include <vector>

#include "../developer.h"
#include "../random_engine.h"
#include "lod.h"

namespace afterhours {

struct InstanceTransform {
  Vector3Type pos{};
  float yaw_deg = 0.f;
  Vector3Type scale{1.f, 1.f, 1.f};
  bool operator==(const InstanceTransform &) const = default;
};

inline std::vector<InstanceTransform> scatter_field(Vector3Type min,
                                                    Vector3Type max, int count,
                                                    RNGStream &rng,
                                                    float scale_min = 1.f,
                                                    float scale_max = 1.f) {
  std::vector<InstanceTransform> out;
  if (count <= 0) return out;
  if (!std::isfinite(min.x) || !std::isfinite(min.y) ||
      !std::isfinite(min.z) || !std::isfinite(max.x) ||
      !std::isfinite(max.z) || !std::isfinite(scale_min) ||
      !std::isfinite(scale_max))
    return out;
  // Guard once so the RNG never sees an inverted range (and never logs one
  // error per instance).
  if (min.x > max.x) std::swap(min.x, max.x);
  if (min.z > max.z) std::swap(min.z, max.z);
  if (scale_min > scale_max) std::swap(scale_min, scale_max);
  out.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; i++) {
    float s = rng.get_float(scale_min, scale_max);
    out.push_back({{rng.get_float(min.x, max.x), min.y,
                    rng.get_float(min.z, max.z)},
                   rng.get_float(0.f, 360.f),
                   {s, s, s}});
  }
  return out;
}

inline std::vector<InstanceTransform>
scatter_field(Vector3Type min, Vector3Type max, int count, uint32_t seed,
              float scale_min = 1.f, float scale_max = 1.f) {
  RNGStream rng(seed);
  return scatter_field(min, max, count, rng, scale_min, scale_max);
}

struct FieldChunkKey {
  int x = 0, z = 0;
  bool operator==(const FieldChunkKey &) const = default;
};

struct FieldChunk {
  FieldChunkKey key;
  std::vector<InstanceTransform> instances;
  mutable Lod lod_state;
  mutable bool lod_seeded = false;
  [[nodiscard]] Vector3Type center(float chunk_size) const {
    return {(key.x + 0.5f) * chunk_size, 0.f, (key.z + 0.5f) * chunk_size};
  }
};

enum class FieldLod { Full, Reduced, Skip };

struct FieldLodBands {
  float full = 40.f;
  float reduced = 90.f;
  float density = 0.25f;
  float margin = 0.15f;
};

namespace detail_field {
[[nodiscard]] inline float chunk_size_or_default(float chunk_size) {
  return std::isfinite(chunk_size) && chunk_size > 0.f ? chunk_size : 16.f;
}
} // namespace detail_field

[[nodiscard]] inline FieldChunkKey
field_chunk_key_for(Vector3Type pos, float chunk_size) {
  chunk_size = detail_field::chunk_size_or_default(chunk_size);
  return {static_cast<int>(std::floor(pos.x / chunk_size)),
          static_cast<int>(std::floor(pos.z / chunk_size))};
}

// Stateless band classification, with no hysteresis. InstanceField::lod
// layers per-chunk hysteresis on top of this.
[[nodiscard]] inline FieldLod field_lod_for(float distance_xz,
                                            const FieldLodBands &bands) {
  if (distance_xz <= bands.full) return FieldLod::Full;
  if (distance_xz <= bands.reduced) return FieldLod::Reduced;
  return FieldLod::Skip;
}

// XZ distance from the camera to the nearest point of the chunk's AABB:
// 0 anywhere inside the chunk, the edge distance outside it.
[[nodiscard]] inline float field_chunk_distance_xz(Vector3Type camera,
                                                   FieldChunkKey key,
                                                   float chunk_size) {
  chunk_size = detail_field::chunk_size_or_default(chunk_size);
  float lo_x = key.x * chunk_size, hi_x = lo_x + chunk_size;
  float lo_z = key.z * chunk_size, hi_z = lo_z + chunk_size;
  float dx = camera.x < lo_x ? lo_x - camera.x
             : camera.x > hi_x ? camera.x - hi_x
                               : 0.f;
  float dz = camera.z < lo_z ? lo_z - camera.z
             : camera.z > hi_z ? camera.z - hi_z
                               : 0.f;
  return std::sqrt(dx * dx + dz * dz);
}

namespace detail_field {
[[nodiscard]] inline float keep_fraction(FieldChunkKey key, size_t index) {
  uint64_t h = static_cast<uint64_t>(static_cast<uint32_t>(key.x)) *
                   0x9e3779b97f4a7c15ull +
               static_cast<uint64_t>(static_cast<uint32_t>(key.z)) *
                   0xc2b2ae3d27d4eb4full +
               static_cast<uint64_t>(index + 1) * 0x165667b19e3779f9ull;
  h ^= h >> 33;
  h *= 0xff51afd7ed558ccdull;
  h ^= h >> 33;
  return static_cast<float>(h >> 40) / 16777216.f;
}

struct NormalizedBands {
  float full, reduced, margin;
};

[[nodiscard]] inline NormalizedBands normalize(const FieldLodBands &bands) {
  float full = std::isfinite(bands.full) ? std::max(0.f, bands.full) : 0.f;
  float reduced =
      std::isfinite(bands.reduced) ? std::max(full, bands.reduced) : full;
  float margin = std::isfinite(bands.margin)
                     ? std::clamp(bands.margin, 0.f, 0.9f)
                     : 0.f;
  return {full, reduced, margin};
}
} // namespace detail_field

struct InstanceField {
  float chunk_size = 16.f;
  std::vector<FieldChunk> chunks;

  void build(std::span<const InstanceTransform> instances, float chunk) {
    chunk_size = detail_field::chunk_size_or_default(chunk);
    chunks.clear();
    // Sort instance indices by chunk key, then group runs: O(n log n)
    // instead of a linear chunk search per instance. The stable sort keeps
    // each chunk's instances in input order.
    std::vector<FieldChunkKey> keys(instances.size());
    for (size_t i = 0; i < instances.size(); i++)
      keys[i] = field_chunk_key_for(instances[i].pos, chunk_size);
    std::vector<size_t> order(instances.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
      return keys[a].z != keys[b].z ? keys[a].z < keys[b].z
                                     : keys[a].x < keys[b].x;
    });
    for (size_t i = 0; i < order.size();) {
      size_t j = i + 1;
      while (j < order.size() && keys[order[j]] == keys[order[i]]) j++;
      FieldChunk c;
      c.key = keys[order[i]];
      c.instances.reserve(j - i);
      for (size_t k = i; k < j; k++) c.instances.push_back(instances[order[k]]);
      chunks.push_back(std::move(c));
      i = j;
    }
  }

  [[nodiscard]] const FieldChunk *chunk_at(Vector3Type pos) const {
    FieldChunkKey k = field_chunk_key_for(pos, chunk_size);
    for (const FieldChunk &c : chunks)
      if (c.key == k) return &c;
    return nullptr;
  }

  [[nodiscard]] size_t count() const {
    size_t n = 0;
    for (const FieldChunk &c : chunks) n += c.instances.size();
    return n;
  }

  void reset_lod_hysteresis() {
    for (FieldChunk &c : chunks) {
      c.lod_state.level = 0;
      c.lod_seeded = false;
    }
  }

  [[nodiscard]] float distance_xz(Vector3Type camera,
                                  const FieldChunk &chunk) const {
    return field_chunk_distance_xz(camera, chunk.key, chunk_size);
  }

  [[nodiscard]] FieldLod lod(Vector3Type camera, const FieldChunk &chunk,
                             const FieldLodBands &bands) const {
    detail_field::NormalizedBands b = detail_field::normalize(bands);
    float d = distance_xz(camera, chunk);
    if (!chunk.lod_seeded) {
      FieldLod l = field_lod_for(d, {.full = b.full, .reduced = b.reduced});
      chunk.lod_state.level = static_cast<int>(l);
      chunk.lod_seeded = true;
      return l;
    }
    int level = chunk.lod_state.update(d, {b.full, b.reduced}, b.margin);
    return static_cast<FieldLod>(level);
  }

  void append_selected(Vector3Type camera, const FieldLodBands &bands,
                       std::vector<InstanceTransform> &out) const {
    float density = std::isfinite(bands.density)
                        ? std::clamp(bands.density, 0.f, 1.f)
                        : 0.f;
    for (const FieldChunk &c : chunks) {
      FieldLod l = lod(camera, c, bands);
      if (l == FieldLod::Skip) continue;
      if (l == FieldLod::Full) {
        out.insert(out.end(), c.instances.begin(), c.instances.end());
      } else {
        for (size_t i = 0; i < c.instances.size(); i++)
          if (detail_field::keep_fraction(c.key, i) < density)
            out.push_back(c.instances[i]);
      }
    }
  }

  [[nodiscard]] std::vector<InstanceTransform>
  selected(Vector3Type camera, const FieldLodBands &bands) const {
    std::vector<InstanceTransform> out;
    append_selected(camera, bands, out);
    return out;
  }
};

}
