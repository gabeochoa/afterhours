#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/wfc.h>

#include <cstdio>
#include <string>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)

enum class Tile { Water, Sand, Grass, Forest, Rock, Register };
static wfc::Tileset<Tile> island() {
  wfc::Tileset<Tile> set;
  set.add(Tile::Water, 2.0).add(Tile::Sand, 1.5).add(Tile::Grass, 5.0)
     .add(Tile::Forest, 2.0).add(Tile::Rock, 0.7).add(Tile::Register, 0.01);
  set.allow(Tile::Water, Tile::Water).allow(Tile::Water, Tile::Sand);
  set.allow(Tile::Sand, Tile::Sand).allow(Tile::Sand, Tile::Grass);
  set.allow(Tile::Grass, Tile::Grass).allow(Tile::Grass, Tile::Forest);
  set.allow(Tile::Forest, Tile::Forest).allow(Tile::Forest, Tile::Rock);
  set.allow(Tile::Rock, Tile::Rock);
  set.allow(Tile::Register, Tile::Grass).allow(Tile::Register, Tile::Register);
  return set;
}
static bool legal(const wfc::Tileset<Tile> &set,
                  const wfc::Result<Tile> &map) {
  for (int y = 0; y < map.height; ++y)
    for (int x = 0; x < map.width; ++x)
      for (int d = 0; d < 4; ++d) {
        const int nx = x + wfc::kDx[d], ny = y + wfc::kDy[d];
        if (nx < 0 || ny < 0 || nx >= map.width || ny >= map.height) continue;
        const int a = set.index_of(map.at(x, y));
        const int b = set.index_of(map.at(nx, ny));
        if (!(set.allowed[d][a] & (1ull << b))) return false;
      }
  return true;
}

int main() {
  const auto set = island();
  wfc::Options<Tile> options;
  options.pins = {{{0, 8}, Tile::Grass}, {{20, 8}, Tile::Register}};
  const auto map = wfc::solve(set, 24, 16, RNGStream("layout"), options);
  CHECK(map.ok);
  CHECK(legal(set, map));
  CHECK(map.at(0, 8) == Tile::Grass && map.at(20, 8) == Tile::Register);

  bool identical = true;
  for (int i = 0; i < 5; ++i)
    identical &= wfc::solve(set, 24, 16, RNGStream("layout"), options).cells ==
                 map.cells;
  CHECK(identical);
  CHECK(wfc::solve(set, 24, 16, RNGStream("other"), options).cells != map.cells);

  int grass = 0, rock = 0;
  for (Tile t : map.cells) {
    grass += t == Tile::Grass;
    rock += t == Tile::Rock;
  }
  CHECK(grass > rock);

  {
    wfc::Tileset<int> directed;
    directed.add(0).add(1);
    directed.allow(0, 0).allow(1, 1);
    directed.allow_directed(0, wfc::Dir::East, 1);
    const auto strip = wfc::solve(directed, 12, 3, RNGStream(7u),
                                  {.pins = {{{0, 1}, 0}, {{11, 1}, 1}}});
    CHECK(strip.ok);
    bool no_western_shore = true;
    for (int y = 0; y < 3; ++y)
      for (int x = 0; x + 1 < 12; ++x)
        no_western_shore &= !(strip.at(x, y) == 1 && strip.at(x + 1, y) == 0);
    CHECK(no_western_shore);
  }

  {
    wfc::Options<Tile> impossible;
    impossible.max_attempts = 4;
    impossible.pins = {{{0, 0}, Tile::Water}, {{1, 0}, Tile::Rock}};
    const auto bad = wfc::solve(set, 8, 8, RNGStream(1u), impossible);
    CHECK(!bad.ok && !bad.message.empty());
    CHECK(!wfc::solve(set, 0, 8, RNGStream(1u)).ok);
    wfc::Options<Tile> off;
    off.pins = {{{99, 0}, Tile::Grass}};
    CHECK(!wfc::solve(set, 8, 8, RNGStream(1u), off).ok);
  }

  {
    wfc::Result<Tile> hand;
    hand.ok = true;
    hand.width = 5;
    hand.height = 3;
    hand.cells = {Tile::Grass, Tile::Grass, Tile::Water, Tile::Water, Tile::Register,
                  Tile::Grass, Tile::Grass, Tile::Water, Tile::Water, Tile::Grass,
                  Tile::Grass, Tile::Grass, Tile::Grass, Tile::Grass, Tile::Grass};
    auto walkable = [](Tile t) { return t == Tile::Grass || t == Tile::Sand; };
    auto name = [](Tile t) { return t == Tile::Register ? std::string("register") : std::string("tile"); };
    const auto good = wfc::validate<Tile>(hand, {{Tile::Register, 1}},
                                          std::pair{0, 0}, walkable, name);
    CHECK(good.ok);
    hand.cells[12] = Tile::Water;
    hand.cells[13] = Tile::Water;
    const auto stranded = wfc::validate<Tile>(hand, {{Tile::Register, 1}},
                                              std::pair{0, 0}, walkable, name);
    CHECK(!stranded.ok && !stranded.problems.empty());
    const auto missing = wfc::validate<Tile>(hand, {{Tile::Rock, 2}},
                                             std::pair{0, 0}, walkable, name);
    CHECK(!missing.ok);
  }

  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
