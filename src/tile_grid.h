#pragma once


#include <cassert>
#include <cstddef>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace afterhours::tile_grid {

struct Cell {
  int x = 0;
  int y = 0;
  bool operator==(const Cell &) const = default;
};

// Row-major tile grid over the caller's tile type (usually an enum).
// Dimensions and storage are private so tiles().size() == width()*height()
// always holds: set()/stamp() are the only mutation paths, and both go
// through in_bounds. at()/set()/index() require an in-bounds cell (assert,
// matching the codebase VALIDATE contract style while staying std-only);
// check in_bounds() first when the cell comes from outside the grid.
template <typename Tile> struct Grid {
  Grid() = default;
  Grid(int width, int height, Tile fill = Tile{})
      : w_(width > 0 ? width : 0), h_(height > 0 ? height : 0),
        tiles_(static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_),
               fill) {}

  [[nodiscard]] int width() const { return w_; }

  [[nodiscard]] int height() const { return h_; }

  [[nodiscard]] const std::vector<Tile> &tiles() const { return tiles_; }

  [[nodiscard]] std::size_t size() const { return tiles_.size(); }

  [[nodiscard]] bool in_bounds(int x, int y) const {
    return x >= 0 && y >= 0 && x < w_ && y < h_;
  }

  [[nodiscard]] bool in_bounds(Cell c) const { return in_bounds(c.x, c.y); }

  [[nodiscard]] std::size_t index(Cell c) const {
    assert(in_bounds(c) && "tile_grid::Grid::index: out-of-bounds cell");
    return static_cast<std::size_t>(c.y) * static_cast<std::size_t>(w_) +
           static_cast<std::size_t>(c.x);
  }

  [[nodiscard]] Tile at(Cell c) const {
    assert(in_bounds(c) && "tile_grid::Grid::at: out-of-bounds cell");
    return tiles_[index(c)];
  }

  void set(Cell c, Tile tile) {
    assert(in_bounds(c) && "tile_grid::Grid::set: out-of-bounds cell");
    tiles_[index(c)] = tile;
  }

private:
  int w_ = 0;
  int h_ = 0;
  std::vector<Tile> tiles_;
};

template <typename Tile>
inline int stamp(Grid<Tile> &grid, std::span<const std::string_view> pattern,
                 std::span<const std::pair<char, std::type_identity_t<Tile>>>
                     legend,
                 int origin_x, int origin_y) {
  int written = 0;
  for (std::size_t row = 0; row < pattern.size(); row++) {
    int y = origin_y + static_cast<int>(row);
    if (y < 0 || y >= grid.height())
      continue;
    for (std::size_t col = 0; col < pattern[row].size(); col++) {
      int x = origin_x + static_cast<int>(col);
      if (x < 0 || x >= grid.width())
        continue;
      char ch = pattern[row][col];
      for (const auto &[legend_ch, tile] : legend) {
        if (legend_ch != ch)
          continue;
        grid.set({x, y}, tile);
        written++;
        break;
      }
    }
  }
  return written;
}

}
