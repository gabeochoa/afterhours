// view_model_depth_test.cpp
// A hand that can't clip into a wall. Rock Bottom reserves the near part
// of the depth range by hand and flushes material batches itself, because
// nothing here would clear depth on its own. The scene puts a brick wall
// closer than the view model's whole depth: drawn with shared depth the
// glove is gone, and in a view-model pass it's whole again, with the wall
// still painted behind it.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/low_level_draw.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static constexpr int W = 480, H = 320;
static const Color LEATHER{176, 96, 48, 255};
static const Color CLOTH{46, 86, 150, 255};
static const Color STONE{150, 155, 160, 255};
static const Color SKY{150, 190, 220, 255};
static Color px(const RGBACapture &c, int x, int y) {
  x = std::max(0, std::min(c.width - 1, x));
  y = std::max(0, std::min(c.height - 1, y));
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return Color{c.pixels[i], c.pixels[i + 1], c.pixels[i + 2], c.pixels[i + 3]};
}
static bool near_color(Color a, Color b, int tol = 14) {
  return std::abs((int)a.r - b.r) <= tol && std::abs((int)a.g - b.g) <= tol &&
         std::abs((int)a.b - b.b) <= tol;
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
  raylib::ExportImage(img, (std::filesystem::path(dir) / name).string().c_str());
}
static Camera3D world_camera() {
  Camera3D cam{};
  cam.position = {0, 0.2f, 0};
  cam.target = {0, 0.1f, -1};
  cam.up = {0, 1, 0};
  cam.fovy = 58.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  return cam;
}
static Camera3D hand_camera() {
  // Its own projection, the way a view model wants: narrower than the
  // world's, so the hand doesn't stretch at the edges.
  Camera3D cam{};
  cam.position = {0, 0, 0};
  cam.target = {0, 0, -1};
  cam.up = {0, 1, 0};
  cam.fovy = 34.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  return cam;
}

static void draw_world() {
  draw_plane(Vector3Type{0, -1.1f, -4}, Vector2Type{20, 14},
             Color{104, 122, 92, 255});
  // Mortar behind the courses, so the gaps aren't holes in the wall.
  draw_cube(Vector3Type{0, 0.1f, -1.6f}, 7.f, 3.4f, 0.2f,
            Color{92, 82, 76, 255});
  // A quarry wall 1.2 out, in courses, drawn with immediate cubes on
  // purpose: those vertices sit in raylib's batch until something flushes
  // them, which is exactly the flush the pass boundary has to do.
  for (int row = 0; row < 7; row++)
    for (int col = -4; col < 4; col++) {
      const int shade = ((row * 7 + col * 13) & 31) - 16;
      const float x = col * 0.62f + (row % 2 ? 0.31f : 0.f);
      draw_cube(Vector3Type{x, -0.95f + row * 0.34f, -1.35f}, 0.58f, 0.3f,
                0.3f,
                Color{(unsigned char)(138 + shade),
                      (unsigned char)(104 + shade / 2),
                      (unsigned char)(84 + shade / 3), 255});
    }
}
static void draw_hand() {
  // Stone first, then fingers closer to the camera, then the cuff. Depth
  // inside the pass should sort these out without help from the order.
  draw_sphere(Vector3Type{0.34f, 0.06f, -3.1f}, 0.34f, STONE);
  draw_cube(Vector3Type{0.42f, -0.28f, -3.f}, 0.62f, 0.62f, 0.3f, LEATHER);
  for (int i = 0; i < 4; i++) {
    const float x = 0.18f + i * 0.17f;
    draw_cylinder_ex(Vector3Type{x, -0.05f, -2.82f},
                     Vector3Type{x + 0.03f, 0.38f - std::abs(i - 1.5f) * 0.06f,
                                 -2.86f},
                     0.075f, 0.068f, 12, LEATHER);
    draw_sphere(Vector3Type{x + 0.03f, 0.38f - std::abs(i - 1.5f) * 0.06f,
                            -2.86f},
                0.07f, LEATHER);
  }
  draw_cube(Vector3Type{0.52f, -0.78f, -2.9f}, 0.7f, 0.5f, 0.36f, CLOTH);
}

static bool pass_independent = false;
static RGBACapture scene(bool view_model) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  graphics::clear_background(SKY);
  Camera3D world = world_camera();
  begin_3d(world);
  draw_world();
  end_3d();
  Camera3D hand = hand_camera();
  if (view_model) {
    // A caller that turned the depth mask off shouldn't quietly get a
    // clear that does nothing.
    disable_depth_mask();
    ScopedViewModel pass(hand);
    pass_independent = pass.independent_depth;
    draw_hand();
  } else {
    begin_3d(hand);
    draw_hand();
    end_3d();
  }
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return shot.value_or(RGBACapture{});
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "view model depth test";
  if (!graphics::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  const RGBACapture before = scene(false);
  const RGBACapture after = scene(true);
  const int leather_before = count_color(before, LEATHER);
  const int leather_after = count_color(after, LEATHER);
  printf("  leather pixels before %d after %d, cloth %d -> %d, stone %d -> %d\n",
         leather_before, leather_after, count_color(before, CLOTH),
         count_color(after, CLOTH), count_color(before, STONE),
         count_color(after, STONE));
  check(pass_independent, "raylib really cleared depth");
  check(leather_before == 0 && count_color(before, CLOTH) == 0,
        "with shared depth the wall takes the whole glove, not a pixel left");
  check(leather_after > 6000, "in its own pass the glove is whole");
  check(count_color(after, CLOTH) > 2000, "the cuff is there too");
  check(count_color(after, STONE) > 300,
        "and the stone shows where the fingers don't cover it");
  // Colour survives a depth clear. A wall pixel far from the hand, and the
  // sky, have to be exactly what they were.
  check(px(before, 30, 160).r == px(after, 30, 160).r &&
            px(before, 30, 160).g == px(after, 30, 160).g &&
            px(before, 30, 160).b == px(after, 30, 160).b,
        "the wall behind the hand keeps its exact colour");
  check(px(before, 470, 20).r == px(after, 470, 20).r &&
            px(before, 470, 20).b == px(after, 470, 20).b,
        "and a brick at the far corner, since the wall fills the frame");
  check(!near_color(px(after, 30, 160), SKY),
        "that sample really is wall, not background");

  // Depth inside the pass is ordinary depth: a near cube drawn first still
  // beats a far cube drawn after it, so material order doesn't decide.
  const RGBACapture order = [&] {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    graphics::clear_background(SKY);
    Camera3D world = world_camera();
    begin_3d(world);
    draw_world();
    end_3d();
    Camera3D hand = hand_camera();
    {
      ScopedViewModel pass(hand);
      draw_cube(Vector3Type{0, 0, -2.4f}, 0.7f, 0.7f, 0.2f,
                Color{40, 90, 230, 255});
      draw_cube(Vector3Type{0, 0, -3.4f}, 1.6f, 1.6f, 0.2f,
                Color{230, 50, 40, 255});
    }
    end_texture_mode();
    auto shot = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    return shot.value_or(RGBACapture{});
  }();
  const Color centre = px(order, W / 2, H / 2);
  printf("  near-first centre rgb(%d,%d,%d)\n", centre.r, centre.g, centre.b);
  check(near_color(centre, Color{40, 90, 230, 255}),
        "the near cube wins even though the far one drew after it");
  check(count_color(order, Color{230, 50, 40, 255}) > 3000,
        "the far cube still shows around it, over the wall");

  // clear_depth on its own, for callers that don't want a second camera.
  const RGBACapture bare = [&] {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    graphics::clear_background(SKY);
    Camera3D world = world_camera();
    begin_3d(world);
    draw_world();
    check(clear_depth(), "clear_depth reports it cleared");
    draw_cube(Vector3Type{0, 0.1f, -3.f}, 2.2f, 1.4f, 0.2f,
              Color{40, 200, 120, 255});
    end_3d();
    end_texture_mode();
    auto shot = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    return shot.value_or(RGBACapture{});
  }();
  check(count_color(bare, Color{40, 200, 120, 255}) > 8000,
        "a cube well behind the wall draws after a bare clear_depth");

  write_shot(before, "before.png");
  write_shot(after, "after.png");
  graphics::shutdown();
  printf("view_model_depth_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
