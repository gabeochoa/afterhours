#include <afterhours/src/tile_grid.h>
#include <afterhours/src/tile_grid_pathfinding.h>

#include <cstdio>
#include <string_view>
#include <utility>
#include <vector>

using namespace afterhours::tile_grid;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

enum class Tile { Empty, Wall, Floor, Actor };

static bool open_tile(Tile tile) { return tile != Tile::Wall; }

int main() {
  {
    Grid<Tile> g(5, 3, Tile::Empty);
    const std::pair<char, Tile> legend[] = {
        {'#', Tile::Wall}, {'.', Tile::Floor}, {'@', Tile::Actor}};
    const std::string_view room[] = {"###", "#.#", "###"};
    CHECK(stamp(g, room, legend, 0, 0) == 9);
    CHECK(g.at({1, 1}) == Tile::Floor);
    const std::string_view actor[] = {" @ "};
    CHECK(stamp(g, actor, legend, 0, 1) == 1);
    CHECK(g.at({1, 1}) == Tile::Actor);
    CHECK(g.at({0, 1}) == Tile::Wall);
  }

  {
    Grid<Tile> g(3, 3, Tile::Empty);
    const std::pair<char, Tile> legend[] = {{'#', Tile::Wall}};
    const std::string_view block[] = {"##", "##"};
    CHECK(stamp(g, block, legend, -1, -1) == 1);
    CHECK(g.at({0, 0}) == Tile::Wall);
    CHECK(stamp(g, block, legend, 2, 2) == 1);
    CHECK(g.at({2, 2}) == Tile::Wall);
    CHECK(stamp(g, block, legend, 10, 10) == 0);
  }

  {
    const std::pair<char, Tile> legend[] = {{'#', Tile::Wall}};
    const std::string_view walls[] = {"#####", "#...#", "#####", "#...#",
                                      "#####"};
    Grid<Tile> walled(5, 5, Tile::Empty);
    stamp(walled, walls, legend, 0, 0);
    auto mask = reachable(walled, {1, 1}, open_tile);
    CHECK(mask[walled.index({2, 1})] == 1);
    CHECK(mask[walled.index({1, 3})] == 0);
    const Cell targets[] = {{2, 1}, {1, 3}, {9, 9}};
    CHECK(!all_targets_reachable(walled, {1, 1}, targets, open_tile));
    auto missing = unreachable_targets(walled, {1, 1}, targets, open_tile);
    CHECK(missing.size() == 2);
    CHECK(missing[0] == (Cell{1, 3}));
    CHECK(missing[1] == (Cell{9, 9}));
    const Cell ok[] = {{2, 1}, {3, 1}};
    CHECK(all_targets_reachable(walled, {1, 1}, ok, open_tile));
    CHECK(reachable(walled, {0, 0}, open_tile) ==
          std::vector<char>(25, 0));
    CHECK(reachable(walled, {-1, 0}, open_tile) ==
          std::vector<char>(25, 0));
  }

  {
    const std::pair<char, Tile> legend[] = {{'#', Tile::Wall},
                                            {'.', Tile::Floor}};
    const std::string_view pat[] = {"#..#", ".##.", "#..#"};
    Grid<Tile> a(6, 4, Tile::Empty), b(6, 4, Tile::Empty);
    for (int run = 0; run < 50; run++) {
      Grid<Tile> c(6, 4, Tile::Empty);
      stamp(c, pat, legend, 1, 0);
      if (run == 0)
        a = c;
      b = c;
      CHECK(a.tiles() == b.tiles());
      CHECK(reachable(a, {1, 1}, open_tile) ==
            reachable(b, {1, 1}, open_tile));
    }
  }

  {
    // OOB contract: in_bounds is the guard; stamp/reachability clip.
    Grid<Tile> g(2, 2, Tile::Empty);
    CHECK(!g.in_bounds({-1, 0}));
    CHECK(!g.in_bounds({0, -1}));
    CHECK(!g.in_bounds({2, 0}));
    CHECK(!g.in_bounds({0, 2}));
    CHECK(g.in_bounds({1, 1}));
    CHECK(g.width() == 2);
    CHECK(g.height() == 2);
    CHECK(g.size() == 4);
    CHECK(g.tiles().size() == 4);
    // Off-grid stamps write nothing and leave storage untouched.
    const std::pair<char, Tile> legend[] = {{'#', Tile::Wall}};
    const std::string_view block[] = {"##", "##"};
    CHECK(stamp(g, block, legend, 10, 10) == 0);
    CHECK(g.tiles() == std::vector<Tile>(4, Tile::Empty));
    // Empty grid: nothing is in bounds, reachability is empty.
    Grid<Tile> empty;
    CHECK(empty.width() == 0);
    CHECK(empty.height() == 0);
    CHECK(!empty.in_bounds({0, 0}));
    CHECK(reachable(empty, {0, 0}, open_tile).empty());
    // Negative dimensions clamp to empty instead of wrapping.
    Grid<Tile> neg(-3, -2, Tile::Wall);
    CHECK(neg.width() == 0);
    CHECK(neg.height() == 0);
    CHECK(neg.tiles().empty());
    // Invariant survives stamping: storage is always width*height.
    Grid<Tile> s(4, 3, Tile::Empty);
    const std::string_view pat[] = {"#.#", ".#."};
    stamp(s, pat, legend, 0, 0);
    CHECK(s.size() == 12);
    CHECK(s.tiles().size() ==
          static_cast<std::size_t>(s.width() * s.height()));
  }

  printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
