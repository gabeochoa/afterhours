#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace afterhours {

template <typename T>
class SpatialGrid2D {
   public:
    explicit SpatialGrid2D(float cell_size = 8.f)
        : cell_size_(cell_size > 1e-4f ? cell_size : 8.f),
          inv_cell_size_(1.f / cell_size_) {}

    void clear() {
        cells_.clear();
        items_.clear();
        ++stamp_;
    }

    void insert(const T& item, float min_x, float min_z, float max_x,
                float max_z) {
        size_t idx = items_.size();
        items_.push_back(Entry{item, min_x, min_z, max_x, max_z, 0});
        int x0 = cell_of(min_x);
        int x1 = cell_of(max_x);
        int z0 = cell_of(min_z);
        int z1 = cell_of(max_z);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                cells_[pack(x, z)].push_back(idx);
            }
        }
    }

    template <typename Fn>
    void query_aabb(float min_x, float min_z, float max_x, float max_z,
                    Fn&& fn) {
        ++stamp_;
        int x0 = cell_of(min_x);
        int x1 = cell_of(max_x);
        int z0 = cell_of(min_z);
        int z1 = cell_of(max_z);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                auto it = cells_.find(pack(x, z));
                if (it == cells_.end()) continue;
                for (size_t idx : it->second) {
                    Entry& e = items_[idx];
                    if (e.last_stamp == stamp_) continue;
                    e.last_stamp = stamp_;
                    if (e.max_x < min_x || e.min_x > max_x || e.max_z < min_z ||
                        e.min_z > max_z) {
                        continue;
                    }
                    fn(e.value);
                }
            }
        }
    }

    // Bounding-square candidates, for a caller that wants to run its own
    // filter anyway.
    template <typename Fn>
    void query_radius_candidates(float cx, float cz, float radius, Fn&& fn) {
        query_aabb(cx - radius, cz - radius, cx + radius, cz + radius,
                   std::forward<Fn>(fn));
    }

    // Exact: an entry is returned when its stored bounds actually meet the
    // circle, so a collider near a corner of the bounding square isn't one.
    template <typename Fn>
    void query_radius(float cx, float cz, float radius, Fn&& fn) {
        if (radius < 0.f) return;
        ++stamp_;
        const int x0 = cell_of(cx - radius);
        const int x1 = cell_of(cx + radius);
        const int z0 = cell_of(cz - radius);
        const int z1 = cell_of(cz + radius);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                auto it = cells_.find(pack(x, z));
                if (it == cells_.end()) continue;
                for (size_t idx : it->second) {
                    Entry& e = items_[idx];
                    if (e.last_stamp == stamp_) continue;
                    e.last_stamp = stamp_;
                    const float nx = std::clamp(cx, e.min_x, e.max_x);
                    const float nz = std::clamp(cz, e.min_z, e.max_z);
                    const float dx = cx - nx;
                    const float dz = cz - nz;
                    if (dx * dx + dz * dz <= radius * radius) fn(e.value);
                }
            }
        }
    }

    size_t size() const { return items_.size(); }

   private:
    struct Entry {
        T value;
        float min_x = 0.f;
        float min_z = 0.f;
        float max_x = 0.f;
        float max_z = 0.f;
        uint32_t last_stamp = 0;
    };

    int cell_of(float v) const {
        return static_cast<int>(std::floor(v * inv_cell_size_));
    }

    static uint64_t pack(int x, int z) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(z));
    }

    float cell_size_ = 8.f;
    float inv_cell_size_ = 0.125f;
    uint32_t stamp_ = 1;
    std::vector<Entry> items_;
    std::unordered_map<uint64_t, std::vector<size_t>> cells_;
};

}  // namespace afterhours
