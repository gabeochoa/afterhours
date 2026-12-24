// None has no rasterizer, so its half of the contract is an honest record:
// the named draw with its tint and tiling, and every UV the emitter sent
// (a clamped or dropped tiling would show up as a max UV of 1).
#define AFTER_HOURS_USE_NONE
#include <afterhours/src/low_level_draw.h>

#include <cassert>
#include <cstdio>
#include <string>

int main() {
  using namespace afterhours;
  capture::enable();
  TextureType checker{};
  checker.width = 64;
  checker.height = 64;

  capture::clear();
  draw_textured_cube(checker, {1, 2, 3}, {18, 0.1f, 14}, Color{10, 20, 30, 255},
                     18, 1, 14);
  int cubes = 0, vertices = 0, uvs = 0;
  float max_u = 0, max_v = 0;
  std::string tiling;
  for (const auto &c : capture::calls()) {
    if (c.op == "textured_cube") {
      cubes++;
      tiling = c.text;
      assert(c.color.r == 10 && c.color.g == 20 && c.color.b == 30);
      assert(c.rect.width == 18 && c.rect.height == 14);
    } else if (c.op == "vertex") {
      vertices++;
    } else if (c.op == "tex_coord") {
      uvs++;
      max_u = std::max(max_u, c.rect.x);
      max_v = std::max(max_v, c.rect.y);
    }
  }
  printf("cube: records=%d vertices=%d uvs=%d max_uv=%g,%g %s\n", cubes,
         vertices, uvs, max_u, max_v, tiling.c_str());
  assert(cubes == 1);
  assert(vertices == 24); // six faces, four corners
  assert(uvs == 24);
  assert(max_u == 18 && max_v == 14);
  assert(tiling == "tile=18,1,14");

  capture::clear();
  draw_textured_quad_3d(checker, {-1, 1, 0}, {-1, -1, 0}, {1, -1, 0},
                        {1, 1, 0}, Color{255, 255, 255, 255}, 3, 2);
  int quads = 0;
  vertices = 0;
  max_u = max_v = 0;
  for (const auto &c : capture::calls()) {
    if (c.op == "textured_quad_3d") quads++;
    if (c.op == "vertex") vertices++;
    if (c.op == "tex_coord") {
      max_u = std::max(max_u, c.rect.x);
      max_v = std::max(max_v, c.rect.y);
    }
  }
  assert(quads == 1 && vertices == 4 && max_u == 3 && max_v == 2);

  capture::clear();
  draw_textured_cube(TextureType{}, {0, 0, 0}, {2, 2, 2},
                     Color{255, 255, 255, 255});
  assert(capture::calls().empty());

  printf("textured_cube_quad_none_test: ok\n");
  return 0;
}
