#pragma once

// Wave Function Collapse over a caller's tile type.
//
// #420 ships the grid, ASCII stamping and reachability, and deferred this
// until games agreed on an adjacency model. The model here is the smallest
// one that is not a toy: weighted tiles, allowed neighbours per direction,
// pins for the placements a level requires, and a caller-supplied seeded
// stream so the same seed is the same map on every platform (RNGStream is
// bit-stable; nothing here iterates a hash table).
//
//   wfc::Tileset<Tile> set;
//   set.add(Tile::Water, 2).add(Tile::Sand, 1.5).add(Tile::Grass, 5);
//   set.allow(Tile::Water, Tile::Water).allow(Tile::Water, Tile::Sand);
//   set.allow(Tile::Sand, Tile::Sand).allow(Tile::Sand, Tile::Grass);
//   set.allow(Tile::Grass, Tile::Grass);
//   auto map = wfc::solve(set, 24, 16, RNGStream("layout"),
//                         {.pins = {{{0, 8}, Tile::Grass}}});
//
// A contradiction is a normal outcome of a tight tileset, not an exception:
// solve retries from the same stream (so retries are deterministic too) and
// answers with attempts and a reason. Validation is separate, because
// "legal adjacencies" and "playable" are different questions.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "random_engine.h"

namespace afterhours::wfc {

enum class Dir { North, East, South, West };
inline constexpr int kDx[4] = {0, 1, 0, -1};
inline constexpr int kDy[4] = {-1, 0, 1, 0};
inline Dir opposite(Dir d) {
  return static_cast<Dir>((static_cast<int>(d) + 2) % 4);
}

template <typename Tile> struct Tileset {
  std::vector<Tile> tiles;
  std::vector<double> weights;
  // allowed[tile][dir] as a bitmask of tile indices. 64 tiles is a tileset,
  // not a limitation anyone has hit; add() says so rather than truncating.
  std::vector<std::uint64_t> allowed[4];

  Tileset &add(Tile tile, double weight = 1.0) {
    if (index_of(tile) >= 0 || tiles.size() >= 64)
      return *this;
    tiles.push_back(tile);
    weights.push_back(weight > 0.0 ? weight : 1.0);
    for (auto &dir : allowed) dir.push_back(0);
    return *this;
  }
  [[nodiscard]] int index_of(Tile tile) const {
    for (size_t i = 0; i < tiles.size(); ++i)
      if (tiles[i] == tile) return static_cast<int>(i);
    return -1;
  }
  // b may sit in direction d from a, and therefore a opposite b.
  Tileset &allow_directed(Tile a, Dir d, Tile b) {
    const int ia = index_of(a), ib = index_of(b);
    if (ia < 0 || ib < 0) return *this;
    allowed[static_cast<int>(d)][ia] |= 1ull << ib;
    allowed[static_cast<int>(opposite(d))][ib] |= 1ull << ia;
    return *this;
  }
  Tileset &allow(Tile a, Tile b) {
    for (Dir d : {Dir::North, Dir::East, Dir::South, Dir::West})
      allow_directed(a, d, b);
    return *this;
  }
};

template <typename Tile> struct Options {
  int max_attempts = 32;
  std::map<std::pair<int, int>, Tile> pins; // (x, y) -> required tile
};

template <typename Tile> struct Result {
  bool ok = false;
  int width = 0, height = 0;
  std::vector<Tile> cells; // row major, only when ok
  int attempts = 0;
  std::string message;
  [[nodiscard]] Tile at(int x, int y) const {
    return cells[static_cast<size_t>(y) * width + x];
  }
};

namespace detail {
template <typename Tile>
bool propagate(const Tileset<Tile> &set, int w, int h,
               std::vector<std::uint64_t> &possible,
               std::deque<int> &queue) {
  while (!queue.empty()) {
    const int cell = queue.front();
    queue.pop_front();
    const int x = cell % w, y = cell / w;
    for (int d = 0; d < 4; ++d) {
      const int nx = x + kDx[d], ny = y + kDy[d];
      if (nx < 0 || ny < 0 || nx >= w || ny >= h)
        continue;
      std::uint64_t supported = 0;
      for (size_t tile = 0; tile < set.tiles.size(); ++tile)
        if (possible[cell] & (1ull << tile))
          supported |= set.allowed[d][tile];
      const int neighbour = ny * w + nx;
      const std::uint64_t next = possible[neighbour] & supported;
      if (next == 0)
        return false; // contradiction
      if (next != possible[neighbour]) {
        possible[neighbour] = next;
        queue.push_back(neighbour);
      }
    }
  }
  return true;
}
} // namespace detail

template <typename Tile>
Result<Tile> solve(const Tileset<Tile> &set, int width, int height,
                   RNGStream rng, const Options<Tile> &options = {}) {
  Result<Tile> out;
  out.width = width;
  out.height = height;
  if (width <= 0 || height <= 0 || set.tiles.empty()) {
    out.message = "wfc needs a size and a tileset";
    return out;
  }
  for (size_t i = 0; i < set.tiles.size(); ++i)
    for (int d = 0; d < 4; ++d)
      if (set.allowed[d][i] == 0) {
        out.message = "a tile has no allowed neighbour in some direction";
        return out;
      }
  for (const auto &[at, tile] : options.pins)
    if (at.first < 0 || at.second < 0 || at.first >= width ||
        at.second >= height || set.index_of(tile) < 0) {
      out.message = "a pin is off the grid or not in the tileset";
      return out;
    }

  const std::uint64_t all =
      set.tiles.size() == 64 ? ~0ull : (1ull << set.tiles.size()) - 1;
  for (int attempt = 1; attempt <= std::max(1, options.max_attempts);
       ++attempt) {
    out.attempts = attempt;
    std::vector<std::uint64_t> possible(
        static_cast<size_t>(width) * height, all);
    std::deque<int> queue;
    for (const auto &[at, tile] : options.pins) {
      const int cell = at.second * width + at.first;
      possible[cell] = 1ull << set.index_of(tile);
      queue.push_back(cell);
    }
    bool alive = detail::propagate(set, width, height, possible, queue);
    while (alive) {
      // Lowest Shannon entropy, ties from the stream. Fixed scan order and
      // a bit-stable rng are the whole determinism story.
      double best = 1e100;
      std::vector<int> candidates;
      for (size_t cell = 0; cell < possible.size(); ++cell) {
        const int count = std::popcount(possible[cell]);
        if (count <= 1)
          continue;
        double total = 0.0, weighted = 0.0;
        for (size_t tile = 0; tile < set.tiles.size(); ++tile)
          if (possible[cell] & (1ull << tile)) {
            total += set.weights[tile];
            weighted += set.weights[tile] * std::log(set.weights[tile]);
          }
        const double entropy = std::log(total) - weighted / total;
        if (entropy < best - 1e-9) {
          best = entropy;
          candidates = {static_cast<int>(cell)};
        } else if (entropy <= best + 1e-9) {
          candidates.push_back(static_cast<int>(cell));
        }
      }
      if (candidates.empty())
        break; // every cell decided
      const int cell =
          candidates[static_cast<size_t>(rng.get_index(candidates))];
      double total = 0.0;
      for (size_t tile = 0; tile < set.tiles.size(); ++tile)
        if (possible[cell] & (1ull << tile)) total += set.weights[tile];
      double pick = rng.get_float(0.f, 1.f) * total;
      int chosen = -1;
      for (size_t tile = 0; tile < set.tiles.size(); ++tile) {
        if (!(possible[cell] & (1ull << tile)))
          continue;
        chosen = static_cast<int>(tile);
        pick -= set.weights[tile];
        if (pick <= 0.0)
          break;
      }
      possible[cell] = 1ull << chosen;
      queue.push_back(cell);
      alive = detail::propagate(set, width, height, possible, queue);
    }
    if (!alive)
      continue;
    out.ok = true;
    out.cells.reserve(possible.size());
    for (std::uint64_t mask : possible)
      out.cells.push_back(set.tiles[std::countr_zero(mask)]);
    return out;
  }
  out.message = "wfc contradicted itself on every attempt; loosen the "
                "tileset or move a pin";
  return out;
}

// Playable, as opposed to legal: required tiles present in number, and
// reachable from the entrance over walkable tiles. Flood fill in fixed
// order, the same discipline as #420's reachability.
template <typename Tile> struct Validation {
  bool ok = true;
  std::vector<std::string> problems;
  std::vector<bool> reachable;
};

template <typename Tile>
Validation<Tile>
validate(const Result<Tile> &map,
         const std::vector<std::pair<Tile, int>> &required,
         std::optional<std::pair<int, int>> entrance,
         const std::function<bool(Tile)> &walkable,
         const std::function<std::string(Tile)> &name_of = {}) {
  Validation<Tile> out;
  if (!map.ok) {
    out.ok = false;
    out.problems.push_back("no map to validate");
    return out;
  }
  auto named = [&](Tile t) { return name_of ? name_of(t) : std::string("tile"); };
  out.reachable.assign(map.cells.size(), false);
  if (entrance) {
    std::deque<std::pair<int, int>> queue;
    const auto [ex, ey] = *entrance;
    if (ex >= 0 && ey >= 0 && ex < map.width && ey < map.height &&
        walkable(map.at(ex, ey))) {
      queue.push_back(*entrance);
      out.reachable[static_cast<size_t>(ey) * map.width + ex] = true;
    } else {
      out.problems.push_back("the entrance is not walkable");
    }
    while (!queue.empty()) {
      const auto [x, y] = queue.front();
      queue.pop_front();
      for (int d = 0; d < 4; ++d) {
        const int nx = x + kDx[d], ny = y + kDy[d];
        if (nx < 0 || ny < 0 || nx >= map.width || ny >= map.height)
          continue;
        const size_t at = static_cast<size_t>(ny) * map.width + nx;
        if (out.reachable[at] || !walkable(map.cells[at]))
          continue;
        out.reachable[at] = true;
        queue.push_back({nx, ny});
      }
    }
  }
  for (const auto &[tile, count] : required) {
    int present = 0, reachable = 0;
    for (size_t i = 0; i < map.cells.size(); ++i)
      if (map.cells[i] == tile) {
        present++;
        // A required thing you interact with from beside it counts when a
        // neighbour is reachable, not only when you can stand on it.
        bool near = out.reachable[i];
        const int x = static_cast<int>(i % map.width);
        const int y = static_cast<int>(i / map.width);
        for (int d = 0; d < 4 && !near; ++d) {
          const int nx = x + kDx[d], ny = y + kDy[d];
          if (nx >= 0 && ny >= 0 && nx < map.width && ny < map.height)
            near = out.reachable[static_cast<size_t>(ny) * map.width + nx];
        }
        if (near) reachable++;
      }
    if (present < count)
      out.problems.push_back("required " + std::to_string(count) + " " +
                             named(tile) + ", found " +
                             std::to_string(present));
    else if (entrance && reachable < count)
      out.problems.push_back(named(tile) + " is placed but not reachable");
  }
  out.ok = out.problems.empty();
  return out;
}

} // namespace afterhours::wfc
