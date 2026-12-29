// Textured cube/quad pixels: a checker with red and blue corner cells,
// rendered front-on with culling and depth testing on. Tilted winding
// would show the far interior (mirrored corners, smaller silhouette),
// clamp-stretched tiling would put tile-1 cells where tile-3 cells belong, and a
// flipped V would put the red cell at the bottom. The same file runs on
// raylib and sokol; none gets its own record test.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include "../src/drawing_helpers_3d.h"
#include "../src/graphics.h"
#include "../src/low_level_draw.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static constexpr int W = 320, H = 320;
static constexpr Color BG{24, 28, 40, 255};
static constexpr Color NO_TINT{255, 255, 255, 255};

struct Px { int r, g, b, a; };
static Px at(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2], c.pixels[i + 3]};
}
static bool near(Px p, int r, int g_, int b, int slack = 40) {
  return std::abs(p.r - r) <= slack && std::abs(p.g - g_) <= slack &&
         std::abs(p.b - b) <= slack;
}

struct Box { int x0, y0, x1, y1, count; };
static Box bbox(const RGBACapture &c) {
  Box b{W, H, -1, -1, 0};
  for (int y = 0; y < c.height; y++)
    for (int x = 0; x < c.width; x++) {
      const Px p = at(c, x, y);
      if (std::abs(p.r - BG.r) <= 8 && std::abs(p.g - BG.g) <= 8 &&
          std::abs(p.b - BG.b) <= 8)
        continue;
      b.x0 = std::min(b.x0, x); b.y0 = std::min(b.y0, y);
      b.x1 = std::max(b.x1, x); b.y1 = std::max(b.y1, y);
      b.count++;
    }
  return b;
}

// Every checker cell centre along one row of cells, against the image
// that was uploaded. Counting row transitions instead would count
// sokol's filtered cell edges as cells of their own.
static int cells_match(const RGBACapture &c, Box b, int tile_x, int tile_y) {
  const int cell_y = 2;
  const int y = b.y0 + static_cast<int>((b.y1 - b.y0 + 1) *
                                         (cell_y + 0.5f) / (8.f * tile_y));
  int matched = 0;
  for (int i = 0; i < 8 * tile_x; i++) {
    const int x = b.x0 + static_cast<int>((b.x1 - b.x0 + 1) * (i + 0.5f) /
                                          (8.f * tile_x));
    const bool dark = (i % 8 + cell_y) % 2 == 0;
    if (dark ? near(at(c, x, y), 18, 18, 22, 30)
             : near(at(c, x, y), 245, 240, 226, 30))
      matched++;
  }
  return matched;
}
static Px rel(const RGBACapture &c, Box b, float fx, float fy) {
  return at(c, b.x0 + static_cast<int>((b.x1 - b.x0) * fx),
            b.y0 + static_cast<int>((b.y1 - b.y0) * fy));
}

static Camera3D front_camera() {
  Camera3D cam{};
  cam.position = {0, 0, 7};
  cam.target = {0, 0, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 45;
  cam.projection = camera::PERSPECTIVE;
  return cam;
}

int main() {
  files::init("textured_cube_quad_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "textured cube quad test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // 64x64 checker, 8 cells across. Red top-left and blue bottom-right
  // break every symmetry a plain checker would hide.
  std::vector<std::uint8_t> pixels(64 * 64 * 4);
  for (int y = 0; y < 64; y++)
    for (int x = 0; x < 64; x++) {
      const int cx = x / 8, cy = y / 8;
      const bool dark = (cx + cy) % 2 == 0;
      Px p = dark ? Px{18, 18, 22, 255} : Px{245, 240, 226, 255};
      if (cx == 0 && cy == 0) p = {220, 40, 36, 255};
      if (cx == 7 && cy == 7) p = {36, 90, 220, 255};
      const size_t i = (static_cast<size_t>(y) * 64 + x) * 4;
      pixels[i] = p.r; pixels[i + 1] = p.g; pixels[i + 2] = p.b; pixels[i + 3] = 255;
    }
  TextureType checker =
      load_texture_from_rgba(pixels.data(), 64, 64, g::TEXTURE_FILTER_POINT);
  set_texture_wrap(checker, TEXTURE_WRAP_REPEAT);
  check(checker.width == 64, "checker uploaded");

  const char *shot_dir = std::getenv("TEXTURED_SHOT_DIR");
  auto render = [&](const char *name, Camera3D cam,
                    const std::function<void()> &scene) {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    disable_backface_culling();
    disable_depth_test();
    g::clear_background(BG);
    begin_3d(cam);
    enable_depth_test();
    enable_depth_mask();
    enable_backface_culling();
    scene();
    end_3d();
    end_texture_mode();
    auto img = capture_render_texture_rgba(rt);
    check(img.has_value() && img->width == W && img->height == H, name);
    if (shot_dir) {
      std::filesystem::create_directories(shot_dir);
      check(capture_render_texture(rt, std::filesystem::path(shot_dir) /
                                           (std::string(name) + ".png")),
            "shot written");
    }
    unload_render_texture(rt);
    return img.value_or(RGBACapture{});
  };

  // Front-on cube, one copy of the image per face.
  const auto cube1 = render("cube_tile1", front_camera(), [&] {
    draw_textured_cube(checker, {0, 0, 0}, {2, 2, 2}, NO_TINT);
  });
  const Box b1 = bbox(cube1);
  const int t1 = cells_match(cube1, b1, 1, 1);
  std::printf("cube tile1: bbox %d,%d..%d,%d px=%d cells=%d/8\n", b1.x0,
              b1.y0, b1.x1, b1.y1, b1.count, t1);
  check(b1.count > 15000, "cube fills a real silhouette");
  check(std::abs((b1.x1 - b1.x0) - (b1.y1 - b1.y0)) <= 3,
        "front face is square");
  check(t1 == 8, "tile 1: all 8 checker cells in place");
  check(near(rel(cube1, b1, 0.06f, 0.06f), 220, 40, 36),
        "red cell top-left: near face, right way up");
  check(near(rel(cube1, b1, 0.94f, 0.94f), 36, 90, 220),
        "blue cell bottom-right: not the mirrored interior");

  // Three copies per axis: the sampler really repeats.
  const auto cube3 = render("cube_tile3", front_camera(), [&] {
    draw_textured_cube(checker, {0, 0, 0}, {2, 2, 2}, NO_TINT, 3, 3, 3);
  });
  const Box b3 = bbox(cube3);
  const int t3 = cells_match(cube3, b3, 3, 3);
  std::printf("cube tile3: bbox %d,%d..%d,%d cells=%d/24\n", b3.x0, b3.y0,
              b3.x1, b3.y1, t3);
  check(t3 == 24, "tile 3: all 24 checker cells in place");
  check(b3.x0 == b1.x0 && b3.x1 == b1.x1, "tiling does not move the box");

  // Per-axis tiling: x repeats, y doesn't.
  const auto cubex = render("cube_tile_x3", front_camera(), [&] {
    draw_textured_cube(checker, {0, 0, 0}, {2, 2, 2}, NO_TINT, 3, 1, 1);
  });
  check(cells_match(cubex, bbox(cubex), 3, 1) == 24,
        "tile_x alone repeats across the front");

  // Tint multiplies the image; a light cell under orange is orange.
  const auto tinted = render("cube_tinted", front_camera(), [&] {
    draw_textured_cube(checker, {0, 0, 0}, {2, 2, 2}, Color{255, 128, 0, 255});
  });
  const Px orange = rel(tinted, bbox(tinted), 1.5f / 8, 0.5f / 8);
  std::printf("tinted light cell: %d,%d,%d\n", orange.r, orange.g, orange.b);
  check(orange.r > 200 && orange.g > 80 && orange.g < 170 && orange.b < 60,
        "tint reaches the pixels");

  // The plaque quad: wider than tall, three copies across, one down.
  const auto quad = render("quad_tile3", front_camera(), [&] {
    draw_textured_quad_3d(checker, {-1.3f, 0.7f, 0}, {-1.3f, -0.7f, 0},
                          {1.3f, -0.7f, 0}, {1.3f, 0.7f, 0}, NO_TINT, 3, 1);
  });
  const Box bq = bbox(quad);
  const int tq = cells_match(quad, bq, 3, 1);
  std::printf("quad: bbox %d,%d..%d,%d cells=%d/24\n", bq.x0, bq.y0, bq.x1,
              bq.y1, tq);
  check(tq == 24, "quad tile_u=3: all 24 cells in place");
  check((bq.x1 - bq.x0) > (bq.y1 - bq.y0) * 1.6, "quad keeps its aspect");
  check(near(rel(quad, bq, 0.02f, 0.06f), 220, 40, 36),
        "quad image starts top-left");

  // The matrix stack moves the box, and pop puts things back for the
  // next draw in the same scene.
  const auto moved = render("cube_matrix", front_camera(), [&] {
    push_matrix();
    translatef(1.1f, 0.4f, 0);
    rotatef(30, 0, 1, 0);
    draw_textured_cube(checker, {0, 0, 0}, {1.4f, 1.4f, 1.4f}, NO_TINT);
    pop_matrix();
  });
  const Box bm = bbox(moved);
  std::printf("matrix cube: bbox %d,%d..%d,%d\n", bm.x0, bm.y0, bm.x1, bm.y1);
  check((bm.x0 + bm.x1) / 2 > (b1.x0 + b1.x1) / 2 + 40,
        "translatef shifted the silhouette right");
  check((bm.y0 + bm.y1) / 2 < (b1.y0 + b1.y1) / 2 - 10,
        "translatef shifted it up");

  // Empty texture draws nothing, and the texture doesn't stay bound for
  // whatever draws next.
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  disable_backface_culling();
  disable_depth_test();
  g::clear_background(BG);
  Camera3D cam = front_camera();
  begin_3d(cam);
  enable_depth_test();
  enable_backface_culling();
  draw_textured_cube(TextureType{}, {0, 0, 0}, {2, 2, 2}, NO_TINT);
  draw_textured_cube(checker, {0, 0, 0}, {2, 2, 2}, NO_TINT);
  end_3d();
  disable_backface_culling();
  disable_depth_test();
  draw_rectangle(RectangleType{4, 4, 30, 30}, Color{30, 200, 90, 255});
  end_texture_mode();
  const auto after = capture_render_texture_rgba(rt);
  check(after.has_value(), "restore scene captured");
  if (after)
    check(near(at(*after, 19, 19), 30, 200, 90, 12),
          "next 2D draw is flat colour, not checker");
  unload_render_texture(rt);

  // The shot a person looks at: tiled floor, a box on it, a plaque.
  Camera3D hero{};
  hero.position = {4.2f, 3.2f, 6.5f};
  hero.target = {0, 0.2f, 0};
  hero.up = {0, 1, 0};
  hero.fovy = 45;
  hero.projection = camera::PERSPECTIVE;
  const auto scene = render("textured_scene", hero, [&] {
    draw_textured_cube(checker, {0, -1.05f, 0}, {9, 0.1f, 7},
                       Color{150, 160, 190, 255}, 6, 1, 5);
    push_matrix();
    translatef(-0.8f, 0, 0.2f);
    rotatef(24, 0, 1, 0);
    draw_textured_cube(checker, {0, 0, 0}, {2, 2, 2}, NO_TINT, 2, 2, 2);
    pop_matrix();
    draw_textured_cube(checker, {1.7f, -0.35f, -0.6f}, {1.3f, 1.3f, 1.3f},
                       Color{255, 196, 120, 255});
    draw_textured_quad_3d(checker, {-1.6f, 2.2f, -2.2f}, {-1.6f, 1.1f, -2.2f},
                          {0.6f, 1.1f, -2.2f}, {0.6f, 2.2f, -2.2f}, NO_TINT);
  });
  const Box bs = bbox(scene);
  std::printf("scene: bbox %d,%d..%d,%d px=%d\n", bs.x0, bs.y0, bs.x1, bs.y1,
              bs.count);
  check(bs.count > 25000, "scene covers much of the frame");

  unload_texture(checker);
  g::shutdown();
  std::printf("textured_cube_quad_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
