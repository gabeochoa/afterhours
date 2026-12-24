#pragma once

// CPU heightfield horizon culling: frustum culling still submits every
// chunk and prop hidden behind a ridge, and GPU occlusion queries answer
// frames late with a readback. This builds an azimuth elevation horizon
// from a height callback once a frame and tests boxes against it.
//
// Fail-open everywhere it is unsure: no horizon, a box outside the angular
// span, a bin the terrain did not cover, a camera under the ground, a box
// closer than the ridge. The horizon takes the minimum elevation across
// each bin's samples, lowers every terrain sample by a margin, raises a
// box top by a safety height, and wants distance past the ridge besides.
//
// That is conservative for terrain whose features are wider than the sample
// spacing, and the spacing is the honest limit: a saddle narrower than the
// azimuth samples at that range, or a spike between rings, is terrain this
// did not see. Tighten bins/rings or raise the margins for such a map
// rather than believing the word conservative harder.

#include "../developer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

namespace afterhours {

struct HorizonOptions {
  int bins = 128;
  int samples_per_bin = 2;
  float fov_half_radians = 65.f * 3.14159265f / 180.f;
  float near_metres = 12.f;
  float far_metres = 550.f;
  float safety_top_metres = 2.5f;
  float height_margin_metres = 2.0f;
  float distance_buffer_metres = 4.0f;
  float structure_shrink_metres = 1.0f;
};

class HorizonCuller {
 public:
  // Height at a world x/z, or nothing outside the terrain. Nothing is a
  // hole the horizon must not paper over, not low ground.
  using HeightSampler = std::function<std::optional<float>(float, float)>;

  explicit HorizonCuller(HorizonOptions options = {}) : options_(options) {}

  bool valid() const { return valid_; }
  const HorizonOptions &options() const { return options_; }
  Vector3Type camera() const { return camera_; }
  float forward_azimuth() const { return forward_; }
  // For a debug view: elevation radians and ridge distance per bin,
  // infinities where the terrain said nothing.
  const std::vector<float> &bin_elevations() const { return elevations_; }
  const std::vector<float> &bin_distances() const { return distances_; }
  std::uint64_t occluders_rasterized() const { return occluders_; }

  // Azimuth convention: atan2(dx, dz), so forward 0 looks down +z.
  void build(const HeightSampler &height, Vector3Type camera,
             float forward_azimuth) {
    camera_ = camera;
    forward_ = forward_azimuth;
    occluders_ = 0;
    const int bins = std::max(1, options_.bins);
    elevations_.assign(bins, -std::numeric_limits<float>::infinity());
    distances_.assign(bins, std::numeric_limits<float>::infinity());
    valid_ = static_cast<bool>(height);
    if (!valid_) return;
    if (const auto ground = height(camera.x, camera.z);
        ground && camera.y < *ground - 0.25f) {
      valid_ = false; // under the slope, the ground would hide the world
      return;
    }
    const int per_bin = std::max(1, options_.samples_per_bin);
    const int samples = bins * per_bin;
    const float width = options_.fov_half_radians * 2.f;
    std::vector<float> ring_min(bins);
    std::vector<int> ring_seen(bins);
    for (float r = options_.near_metres; r <= options_.far_metres;
         r += std::clamp(4.f + r * 0.01f, 4.f, 10.f)) {
      ring_min.assign(bins, std::numeric_limits<float>::infinity());
      ring_seen.assign(bins, 0);
      for (int s = 0; s < samples; ++s) {
        const float offset = -options_.fov_half_radians +
                             (float(s) + 0.5f) * width / float(samples);
        const int bin = s / per_bin;
        const float azimuth = forward_ + offset;
        const auto h = height(camera.x + r * std::sin(azimuth),
                              camera.z + r * std::cos(azimuth));
        if (!h) continue;
        const float elevation =
            std::atan2(*h - options_.height_margin_metres - camera.y, r);
        ring_min[bin] = std::min(ring_min[bin], elevation);
        ++ring_seen[bin];
      }
      for (int b = 0; b < bins; ++b) {
        // A bin only partly over the terrain contributes nothing at this
        // ring: the unseen half could be the gap everything shows through.
        if (ring_seen[b] != per_bin) continue;
        if (ring_min[b] > elevations_[b]) {
          elevations_[b] = ring_min[b];
          distances_[b] = r;
        }
      }
    }
  }

  // A large solid structure as an occluder, shrunk on every side first so
  // the raised horizon sits inside the real silhouette. Which boxes are
  // solid enough is the game's call; a hand-inflated placement box will
  // swallow rooflines, so pass measured bounds.
  void rasterize_occluder(Vector3Type min, Vector3Type max) {
    if (!valid_) return;
    const float s = options_.structure_shrink_metres;
    const Vector3Type lo{min.x + s, min.y + s, min.z + s};
    const Vector3Type hi{max.x - s, max.y - s, max.z - s};
    if (hi.x <= lo.x || hi.y <= lo.y || hi.z <= lo.z) return;
    float az_min = 0, az_max = 0;
    if (!azimuth_span(lo, hi, az_min, az_max)) return;
    const float closest = closest_distance(lo, hi);
    if (closest <= 4.f) return;
    const float elevation = std::atan2(hi.y - camera_.y, closest);
    bool raised = false;
    for (int b = bin_for(az_min); b <= bin_for(az_max); ++b) {
      if (elevation > elevations_[b]) {
        elevations_[b] = elevation;
        distances_[b] = closest;
        raised = true;
      }
    }
    if (raised) ++occluders_;
  }

  [[nodiscard]] bool is_occluded(Vector3Type min, Vector3Type max) const {
    if (!valid_ || elevations_.empty()) return false;
    float az_min = 0, az_max = 0;
    if (!azimuth_span(min, max, az_min, az_max)) return false;
    const float closest = closest_distance(min, max);
    if (closest <= 0.f) return false;
    const float object = std::atan2(
        max.y + options_.safety_top_metres - camera_.y, closest);
    for (int b = bin_for(az_min); b <= bin_for(az_max); ++b) {
      if (!std::isfinite(elevations_[b]) || !std::isfinite(distances_[b]))
        return false;
      if (!(object + 0.0004f < elevations_[b])) return false;
      if (!(closest > distances_[b] + options_.distance_buffer_metres))
        return false;
    }
    return true;
  }

 private:
  static float wrap_pi(float a) {
    constexpr float pi = 3.14159265f;
    while (a > pi) a -= 2.f * pi;
    while (a < -pi) a += 2.f * pi;
    return a;
  }
  int bin_for(float offset) const {
    const float width = options_.fov_half_radians * 2.f /
                        float(std::max(1, options_.bins));
    return std::clamp(int(std::floor((offset + options_.fov_half_radians) /
                                     width)),
                      0, std::max(1, options_.bins) - 1);
  }
  float closest_distance(Vector3Type min, Vector3Type max) const {
    const float dx = std::max({min.x - camera_.x, 0.f, camera_.x - max.x});
    const float dz = std::max({min.z - camera_.z, 0.f, camera_.z - max.z});
    return std::sqrt(dx * dx + dz * dz);
  }
  bool azimuth_span(Vector3Type min, Vector3Type max, float &az_min,
                    float &az_max) const {
    az_min = std::numeric_limits<float>::infinity();
    az_max = -std::numeric_limits<float>::infinity();
    for (const auto [x, z] : {std::pair{min.x, min.z}, {min.x, max.z},
                              {max.x, min.z}, {max.x, max.z}}) {
      const float offset =
          wrap_pi(std::atan2(x - camera_.x, z - camera_.z) - forward_);
      if (std::abs(offset) > options_.fov_half_radians) return false;
      az_min = std::min(az_min, offset);
      az_max = std::max(az_max, offset);
    }
    return true;
  }

  HorizonOptions options_;
  Vector3Type camera_{};
  float forward_ = 0;
  bool valid_ = false;
  std::vector<float> elevations_, distances_;
  std::uint64_t occluders_ = 0;
};

} // namespace afterhours
