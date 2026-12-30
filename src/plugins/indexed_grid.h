#pragma once

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace afterhours {

// A dense palette of cells over a rectangle, sampled by world position.
// Bounds are half-open, so a point on the upper edge belongs to the next
// map rather than this one, and a missing or outside cell answers with
// nothing instead of a neighbour's value.
template <typename T>
class IndexedGrid {
   public:
    IndexedGrid() = default;
    IndexedGrid(float origin_x, float origin_z, float cell_size, int width,
                int height)
        : origin_x_(origin_x),
          origin_z_(origin_z),
          cell_size_(cell_size > 1e-6f ? cell_size : 1.f),
          width_(width > 0 ? width : 0),
          height_(height > 0 ? height : 0),
          cells_(static_cast<size_t>(width_) * static_cast<size_t>(height_)) {}

    int width() const { return width_; }
    int height() const { return height_; }
    float cell_size() const { return cell_size_; }
    std::pair<float, float> origin() const { return {origin_x_, origin_z_}; }

    bool set(int x, int z, T value) {
        if (!inside(x, z)) return false;
        cells_[index(x, z)] = std::move(value);
        return true;
    }
    void clear_cell(int x, int z) {
        if (inside(x, z)) cells_[index(x, z)].reset();
    }
    void clear() { cells_.assign(cells_.size(), std::nullopt); }

    std::optional<T> cell(int x, int z) const {
        return inside(x, z) ? cells_[index(x, z)] : std::nullopt;
    }

    // Which cell a world point falls in, if any does.
    std::optional<std::pair<int, int>> cell_at(float x, float z) const {
        const int cx = static_cast<int>(std::floor((x - origin_x_) / cell_size_));
        const int cz = static_cast<int>(std::floor((z - origin_z_) / cell_size_));
        if (!inside(cx, cz)) return std::nullopt;
        return std::pair{cx, cz};
    }

    std::optional<T> sample(float x, float z) const {
        auto cell = cell_at(x, z);
        return cell ? cells_[index(cell->first, cell->second)] : std::nullopt;
    }

    // World rectangle of one cell, for drawing or for a neighbouring map.
    std::optional<std::pair<std::pair<float, float>, std::pair<float, float>>>
    cell_bounds(int x, int z) const {
        if (!inside(x, z)) return std::nullopt;
        const float x0 = origin_x_ + x * cell_size_;
        const float z0 = origin_z_ + z * cell_size_;
        return std::pair{std::pair{x0, z0},
                         std::pair{x0 + cell_size_, z0 + cell_size_}};
    }

   private:
    bool inside(int x, int z) const {
        return x >= 0 && z >= 0 && x < width_ && z < height_;
    }
    size_t index(int x, int z) const {
        return static_cast<size_t>(z) * static_cast<size_t>(width_) +
               static_cast<size_t>(x);
    }

    float origin_x_ = 0.f;
    float origin_z_ = 0.f;
    float cell_size_ = 1.f;
    int width_ = 0;
    int height_ = 0;
    std::vector<std::optional<T>> cells_;
};

} // namespace afterhours
