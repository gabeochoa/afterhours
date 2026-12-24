// A read-only camera has to draw. None of the backends modifies the
// caller's Camera3D — raylib takes it by value, sokol reads its fields,
// and the shared sync_begin_3d was already const — so begin_3d, the
// scoped form and the billboards all take const Camera3D&. Compiling is
// half the evidence here; the other half is that the const camera's frame
// is byte-identical to the mutable one's.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <type_traits>
#include <vector>

#include "../src/drawing_helpers.h"
#include "../src/drawing_helpers_3d.h"
#include "../src/graphics.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0, failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

// The signatures themselves, so a backend can't quietly go back to a
// mutable reference while this file still happens to compile.
static_assert(std::is_invocable_v<decltype(&begin_3d), const Camera3D &>);
static_assert(std::is_constructible_v<ScopedMode3D, const Camera3D &>);
static_assert(std::is_invocable_v<decltype(&draw_billboard), const Camera3D &,
                                  TextureType, Vector3Type, float, Color>);

static constexpr int W = 320, H = 320;
static const Color kBg{16, 22, 38, 255};
static const Color kRed{235, 45, 45, 255};

static long count_color(const RGBACapture &c, Color want) {
  long n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (std::abs(int(c.pixels[i]) - want.r) <= 16 &&
        std::abs(int(c.pixels[i + 1]) - want.g) <= 16 &&
        std::abs(int(c.pixels[i + 2]) - want.b) <= 16)
      n++;
  return n;
}

static RGBACapture render(const std::function<void()> &draw) {
#ifdef AFTER_HOURS_SOKOL
  g::begin_drawing();
  g::clear_background(kBg);
  draw();
  g::end_drawing();
  auto shot = capture_render_texture_rgba(g::get_render_texture());
  return shot ? *shot : RGBACapture{};
#else
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  g::clear_background(kBg);
  draw();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return shot ? *shot : RGBACapture{};
#endif
}

struct Holder {
  Camera3D camera;
  // The shape rockbottom actually hit: a camera you can only reach
  // through a const view of the thing that owns it.
  const Camera3D &view() const { return camera; }
};

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("const_camera_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "const camera test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  Camera3D mutable_cam{};
  mutable_cam.position = {4, 3, 7};
  mutable_cam.target = {0, 0, 0};
  mutable_cam.up = {0, 1, 0};
  mutable_cam.fovy = 45;
  mutable_cam.projection = camera::PERSPECTIVE;
  const Holder holder{mutable_cam};
  const Camera3D &cam = holder.view();

  std::vector<uint8_t> white(8 * 8 * 4, 255);
  TextureType tex =
      load_texture_from_rgba(white.data(), 8, 8, g::TEXTURE_FILTER_POINT);

  const auto geometry = [&] {
    draw_plane({0, -1.2f, 0}, {10, 7}, Color{38, 84, 72, 255});
    draw_cube({-1.2f, 0, 0}, 1.8f, 1.8f, 1.8f, kRed);
    draw_sphere({1.6f, 0.2f, 0.4f}, 0.8f, Color{45, 110, 235, 255});
  };

  auto from_mutable = render([&] {
    begin_3d(mutable_cam);
    geometry();
    end_3d();
  });
  auto from_const = render([&] {
    begin_3d(cam);
    geometry();
    end_3d();
  });
  auto from_scope = render([&] {
    ScopedMode3D scope(cam);
    geometry();
  });
  std::printf("  red pixels: mutable %ld const %ld scoped %ld\n",
              count_color(from_mutable, kRed), count_color(from_const, kRed),
              count_color(from_scope, kRed));
  check(count_color(from_const, kRed) > 1500,
        "a const camera draws real pixels");
  check(from_const.pixels == from_mutable.pixels,
        "the const frame is byte-identical to the mutable one");
  check(from_scope.pixels == from_mutable.pixels,
        "ScopedMode3D takes the const camera to the same frame");

  // A temporary works too, which a mutable reference never allowed.
  auto from_temporary = render([&] {
    begin_3d(Holder{mutable_cam}.view());
    geometry();
    end_3d();
  });
  check(from_temporary.pixels == from_mutable.pixels,
        "a camera reached through a temporary draws the same frame");

  auto billboard = render([&] {
    ScopedMode3D scope(cam);
    draw_billboard(cam, tex, {0, 0, 0}, 2.5f, kRed);
    draw_billboard_rec(cam, tex, RectangleType{0, 0, 8, 8}, {2.2f, 0, 0},
                       {1.2f, 1.2f}, Color{60, 200, 110, 255});
    draw_billboard_pro(cam, tex, RectangleType{0, 0, 8, 8}, {-2.2f, 0, 0},
                       {0, 1, 0}, {1.2f, 1.2f}, {0.6f, 0.6f}, 20.f,
                       Color{245, 205, 45, 255});
  });
  std::printf("  billboards: red %ld green %ld yellow %ld\n",
              count_color(billboard, kRed),
              count_color(billboard, Color{60, 200, 110, 255}),
              count_color(billboard, Color{245, 205, 45, 255}));
  check(count_color(billboard, kRed) > 1000,
        "billboards accept the const camera and land pixels");

  // update_camera really does modify its camera, so it keeps the mutable
  // reference and mutable callers are unaffected.
  const Vector3Type before = mutable_cam.position;
  update_camera(mutable_cam, camera::CUSTOM);
  check(mutable_cam.position.x == before.x,
        "update_camera still takes a mutable camera");
  check(cam.position.x == 4.f && cam.fovy == 45.f,
        "drawing never touched the caller's camera");

  unload_texture(tex);
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}
