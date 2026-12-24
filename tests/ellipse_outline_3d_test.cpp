// ellipse_outline_3d_test.cpp
// Rings on water. Rock Bottom's splash needs a hollow ring on the XZ
// plane and draw_ellipse_3d only fills, so the scenery built quads by
// hand. The test renders the real thing headless and reads pixels back:
// water at the centre, ring colour at the radius on both axes, and water
// again just inside and outside the band. Points are located by projecting
// them, so nothing here depends on a hand-computed pixel.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static constexpr int W = 480, H = 320;
static const Color WATER{24, 90, 140, 255};
static const Color FOAM{240, 250, 255, 255};

static Color px(const RGBACapture &c, int x, int y) {
  x = std::max(0, std::min(c.width - 1, x));
  y = std::max(0, std::min(c.height - 1, y));
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return Color{c.pixels[i], c.pixels[i + 1], c.pixels[i + 2], c.pixels[i + 3]};
}
static bool near_color(Color a, Color b, int tol = 12) {
  return std::abs((int)a.r - b.r) <= tol && std::abs((int)a.g - b.g) <= tol &&
         std::abs((int)a.b - b.b) <= tol;
}
static Color at(const RGBACapture &c, Camera3D cam, Vector3Type p) {
  const Vector2Type s = get_world_to_screen(p, cam, W, H);
  return px(c, (int)std::lround(s.x), (int)std::lround(s.y));
}
static int count_color(const RGBACapture &c, Color want) {
  int n = 0;
  for (int y = 0; y < c.height; y++)
    for (int x = 0; x < c.width; x++)
      if (near_color(px(c, x, y), want)) n++;
  return n;
}
static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(
      img, (std::filesystem::path(dir) / name).string().c_str());
}

static Camera3D scene_camera() {
  Camera3D cam{};
  cam.position = {0.f, 7.f, 9.f};
  cam.target = {0.f, 0.f, 0.f};
  cam.up = {0.f, 1.f, 0.f};
  cam.fovy = 45.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  return cam;
}

// The same water and the same stone either way; only the splash changes.
static RGBACapture scene(bool outline, int segments = 48,
                         float thickness = 0.34f) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  graphics::clear_background(Color{150, 190, 215, 255});
  Camera3D cam = scene_camera();
  begin_3d(cam);
  draw_plane(Vector3Type{0, 0, 0}, Vector2Type{16, 16}, WATER);
  if (outline) {
    draw_ellipse_outline_3d(Vector3Type{0, 0.02f, 0}, 0.9f, 0.65f, 0.16f,
                            FOAM, segments);
    draw_ellipse_outline_3d(Vector3Type{0, 0.02f, 0}, 1.9f, 1.35f, 0.2f,
                            FOAM, segments);
    draw_ellipse_outline_3d(Vector3Type{0, 0.02f, 0}, 3.f, 2.1f, thickness,
                            FOAM, segments);
  } else {
    draw_ellipse_3d(Vector3Type{0, 0.02f, 0}, 3.f, 2.1f, FOAM);
  }
  draw_sphere(Vector3Type{0, 0.25f, 0}, 0.3f, Color{90, 86, 80, 255});
  end_3d();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return shot.value_or(RGBACapture{});
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "ellipse outline 3d test";
  if (!graphics::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  Camera3D cam = scene_camera();
  const RGBACapture after = scene(true);
  const RGBACapture before = scene(false);
  check(after.width == W && after.height == H, "the capture is the scene");

  // Centre is under the stone, so sample beside it inside the first ring.
  const Color centre = at(after, cam, {0.45f, 0.02f, 0});
  printf("  centre rgb(%d,%d,%d), foam pixels before %d after %d\n", centre.r,
         centre.g, centre.b, count_color(before, FOAM),
         count_color(after, FOAM));
  check(near_color(centre, WATER), "the centre stays water-coloured");
  check(near_color(at(before, cam, {0.45f, 0.02f, 0}), FOAM),
        "the filled version covers that same spot, which was the only option");
  for (const auto &[label, p] :
       {std::pair<const char *, Vector3Type>{"+x radius", {3.f, 0.02f, 0}},
        {"-x radius", {-3.f, 0.02f, 0}},
        {"+z radius", {0, 0.02f, 2.1f}},
        {"-z radius", {0, 0.02f, -2.1f}},
        {"middle ring +x", {1.9f, 0.02f, 0}},
        {"inner ring +z", {0, 0.02f, 0.65f}}}) {
    const Color got = at(after, cam, p);
    printf("  %s rgb(%d,%d,%d)\n", label, got.r, got.g, got.b);
    check(near_color(got, FOAM), std::string("foam at the ") + label);
  }
  check(near_color(at(after, cam, {2.45f, 0.02f, 0}), WATER),
        "water again between the rings");
  check(near_color(at(after, cam, {3.7f, 0.02f, 0}), WATER),
        "and outside the outer band, so the band is the thickness asked for");
  check(near_color(at(after, cam, {0, 0.02f, 2.8f}), WATER),
        "outside on the z axis too");
  check(count_color(after, FOAM) * 2 < count_color(before, FOAM),
        "three rings still paint far less foam than one filled patch");

  // Thickness and segments do what they say, and degenerate calls draw
  // nothing rather than something strange.
  const RGBACapture thick = scene(true, 48, 1.2f);
  check(count_color(thick, FOAM) > count_color(after, FOAM) + 500,
        "a thicker band paints measurably more");
  const RGBACapture coarse = scene(true, 3);
  check(count_color(coarse, FOAM) > 200,
        "three segments is a triangle ring, not a crash");
  const RGBACapture zero = scene(true, 48, 0.f);
  check(near_color(at(zero, cam, {3.f, 0.02f, 0}), WATER),
        "zero thickness draws no outer ring");

  write_shot(before, "before.png");
  write_shot(after, "after.png");
  graphics::shutdown();
  printf("ellipse_outline_3d_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
