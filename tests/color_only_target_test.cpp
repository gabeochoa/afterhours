// Colour-only render targets: no depth attachment, the same 2D pixels
// as a normal target, and no occlusion when 3D goes into one. The
// benchmark at the end prints what this machine actually does with
// many begin/clear/draw/end cycles; it asserts no speedup, because the
// 6.6x mailboy saw was their tile GPU and a CI box owes nobody that
// number. Same file on raylib and sokol.

#include <algorithm>
#include <chrono>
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

static constexpr int W = 320, H = 240;
static constexpr Color CLEAR{26, 30, 44, 255};

static std::array<int, 3> at(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2]};
}

int main() {
  files::init("color_only_target_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "color only target test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // A small texture so the equality scene samples as well as fills.
  std::vector<std::uint8_t> pixels(32 * 32 * 4);
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 32; x++) {
      const size_t i = (static_cast<size_t>(y) * 32 + x) * 4;
      const bool dark = (x / 8 + y / 8) % 2 == 0;
      pixels[i] = dark ? 40 : 240;
      pixels[i + 1] = dark ? 60 : 40;
      pixels[i + 2] = dark ? 90 : 120;
      pixels[i + 3] = 255;
    }
  TextureType tex = load_texture_from_rgba(pixels.data(), 32, 32);

  auto scene = [&] {
    draw_rectangle(RectangleType{18, 18, 180, 110}, Color{52, 72, 110, 255});
    draw_rectangle_rounded(RectangleType{40, 40, 150, 80}, 0.25f, 8,
                           Color{230, 140, 60, 255});
    draw_circle(230, 80, 46, Color{70, 190, 150, 255});
    draw_circle(262, 106, 34, Color{220, 80, 90, 170});
    {
      blend_scope additive(blend::Mode::Additive);
      draw_circle(110, 160, 38, Color{60, 90, 140, 255});
      draw_circle(140, 160, 38, Color{90, 60, 40, 255});
    }
    draw_line_ex({16, 214}, {304, 196}, 3, Color{240, 240, 245, 255});
    draw_triangle({240, 150}, {304, 150}, {272, 205}, Color{250, 210, 90, 255});
    draw_texture_rec(tex, RectangleType{0, 0, 32, 32}, {24, 150},
                     Color{255, 255, 255, 255});
    draw_text("mail 42", 196, 18, 20, Color{245, 245, 250, 255});
  };

  auto normal = load_render_texture(W, H);
  auto color_only = load_color_only_render_texture(W, H);
#ifdef AFTER_HOURS_SOKOL
  std::printf("normal depth image=%u view=%u; colour-only depth image=%u view=%u\n",
              normal.depth_img_id, normal.depth_view_id,
              color_only.depth_img_id, color_only.depth_view_id);
  check(normal.depth_img_id != 0 && normal.depth_view_id != 0,
        "normal target really has depth to skip");
  check(color_only.color_img_id != 0 && color_only.tex_view_id != 0,
        "colour-only target has colour");
  check(color_only.depth_img_id == 0 && color_only.depth_view_id == 0,
        "colour-only target allocated no depth");
#else
  std::printf("normal fbo=%u colour=%u depth=%u; colour-only fbo=%u colour=%u depth=%u\n",
              normal.id, normal.texture.id, normal.depth.id, color_only.id,
              color_only.texture.id, color_only.depth.id);
  check(normal.depth.id != 0, "normal target really has depth to skip");
  check(color_only.id != 0 && color_only.texture.id != 0,
        "colour-only target has colour");
  check(color_only.depth.id == 0, "colour-only target allocated no depth");
  check(raylib::rlFramebufferComplete(color_only.id),
        "colour-only framebuffer is complete");
#endif

  // Poison both targets first, so a clear that doesn't run can't pass
  // by leaving fresh zeros behind.
  for (auto *rt : {&normal, &color_only}) {
    begin_texture_mode(*rt, Color{255, 0, 255, 255});
    end_texture_mode();
  }
  begin_texture_mode(normal, CLEAR);
  scene();
  end_texture_mode();
  begin_texture_mode(color_only, CLEAR);
  scene();
  end_texture_mode();
  const auto a = capture_render_texture_rgba(normal);
  const auto b = capture_render_texture_rgba(color_only);
  check(a.has_value() && b.has_value(), "both targets read back");
  int differing = 0;
  int worst = 0;
  if (a && b) {
    for (size_t i = 0; i < std::min(a->pixels.size(), b->pixels.size()); i++) {
      const int d = std::abs(int(a->pixels[i]) - int(b->pixels[i]));
      worst = std::max(worst, d);
      if (i % 4 == 0 && (a->pixels[i] != b->pixels[i] ||
                         a->pixels[i + 1] != b->pixels[i + 1] ||
                         a->pixels[i + 2] != b->pixels[i + 2] ||
                         a->pixels[i + 3] != b->pixels[i + 3]))
        differing++;
    }
  }
  std::printf("2D equality: %d/%d pixels differ, worst channel %d\n",
              differing, W * H, worst);
  check(differing == 0, "colour-only 2D pixels match the normal target byte for byte");
  if (b) {
    check(at(*b, 4, 4) == std::array<int, 3>{CLEAR.r, CLEAR.g, CLEAR.b},
          "the folded-in clear replaced the poison");
  }

  if (const char *dir = std::getenv("COLOR_ONLY_SHOT_DIR")) {
    std::filesystem::create_directories(dir);
    capture_render_texture(normal, std::filesystem::path(dir) / "normal.png");
    capture_render_texture(color_only, std::filesystem::path(dir) / "color_only.png");
  }
  // Asking for a clear while the pass is already open has to mean it.
  begin_texture_mode(color_only);
  draw_rectangle(RectangleType{0, 0, W, H}, Color{255, 0, 255, 255});
  begin_texture_mode(color_only, Color{12, 90, 40, 255});
  draw_rectangle(RectangleType{10, 10, 20, 20}, Color{255, 255, 255, 255});
  end_texture_mode();
  const auto reopened = capture_render_texture_rgba(color_only);
  if (reopened)
    std::printf("reopened clear sample: %d,%d,%d\n", at(*reopened, 200, 120)[0],
                at(*reopened, 200, 120)[1], at(*reopened, 200, 120)[2]);
  check(reopened && at(*reopened, 200, 120) == std::array<int, 3>{12, 90, 40},
        "clear on an open pass still clears");

  // The boundary, in pixels. A near green cube goes down first and a
  // far red one second, with the depth test on: the normal target
  // keeps green in front, the colour-only one has nothing to test
  // against, so red paints over it.
  auto cubes = [&](g::RenderTextureType &rt) {
    begin_texture_mode(rt, CLEAR);
    Camera3D cam{};
    cam.position = {0, 0, 8};
    cam.target = {0, 0, 0};
    cam.up = {0, 1, 0};
    cam.fovy = 45;
    cam.projection = camera::PERSPECTIVE;
    begin_3d(cam);
    enable_depth_test();
    enable_depth_mask();
    draw_cube({0, 0, 2}, 1.6f, 1.6f, 1.6f, Color{30, 200, 90, 255});
    draw_cube({0, 0, -2}, 3.2f, 3.2f, 3.2f, Color{220, 40, 36, 255});
    end_3d();
    disable_depth_test();
    end_texture_mode();
    return capture_render_texture_rgba(rt);
  };
  const auto depthful = cubes(normal);
  const auto depthless = cubes(color_only);
  if (depthful && depthless) {
    const auto cn = at(*depthful, W / 2, H / 2);
    const auto cc = at(*depthless, W / 2, H / 2);
    std::printf("centre, near drawn first: normal %d,%d,%d colour-only %d,%d,%d\n",
                cn[0], cn[1], cn[2], cc[0], cc[1], cc[2]);
    check(cn[1] > 150 && cn[0] < 90, "depth keeps the near cube in front");
    check(cc[0] > 170 && cc[1] < 90,
          "colour-only has no occlusion: draw order decides");
  } else {
    check(false, "cube targets read back");
  }

  // The shot: the equality scene again, both targets side by side in a
  // target of their own, normal on the left.
  begin_texture_mode(normal, CLEAR);
  scene();
  end_texture_mode();
  begin_texture_mode(color_only, CLEAR);
  scene();
  end_texture_mode();
  {
    const char *dir = std::getenv("COLOR_ONLY_SHOT_DIR");
    auto combined = load_color_only_render_texture(W * 2 + 8, H);
    begin_texture_mode(combined, Color{10, 10, 14, 255});
    draw_render_texture(normal, 0, 0, Color{255, 255, 255, 255});
    draw_render_texture(color_only, W + 8, 0, Color{255, 255, 255, 255});
    end_texture_mode();
    const auto both = capture_render_texture_rgba(combined);
    check(both && at(*both, 100, 60) == at(*both, W + 108, 60) &&
              at(*both, 100, 60) == std::array<int, 3>{230, 140, 60},
          "both targets composite with the same pixels");
    if (dir) {
      std::filesystem::create_directories(dir);
      check(capture_render_texture(combined, std::filesystem::path(dir) /
                                                 "color_only_side_by_side.png"),
            "shot written");
    }
    unload_render_texture(combined);
  }
  unload_render_texture(normal);
  unload_render_texture(color_only);

  // ---- Benchmark ----------------------------------------------------
  // A layer repainted whole, over and over: begin, clear, a UI's worth
  // of shapes, end. Each repetition finishes with a readback, which is
  // the sync that stops the GPU queue from hiding the work; that
  // readback is in every number and identical across arms, so it makes
  // the ratios here smaller than the pass cost alone would.
  constexpr int BW = 1024, BH = 1024;
  const int cycles = [] {
    const char *e = std::getenv("COLOR_ONLY_BENCH_CYCLES");
    return e ? std::max(10, std::atoi(e)) : 40;
  }();
  constexpr int REPS = 7;
  auto draw_few = [] {
    for (int i = 0; i < 8; i++)
      draw_rectangle(RectangleType{float(i * 128 + 8), 200, 112, 600},
                     Color{52, 72, 110, 255});
  };
  auto draw_layer = [] {
    for (int i = 0; i < 24; i++) {
      const float x = float((i % 6) * 170 + 12), y = float((i / 6) * 250 + 14);
      draw_rectangle_rounded(RectangleType{x, y, 146, 210}, 0.12f, 6,
                             Color{52, 72, 110, 255});
      draw_rectangle(RectangleType{x + 12, y + 16, 110, 14},
                     Color{220, 226, 238, 255});
      draw_circle(int(x + 40), int(y + 90), 26, Color{230, 140, 60, 200});
      draw_circle(int(x + 86), int(y + 90), 26, Color{70, 190, 150, 200});
      draw_line_ex({x + 10, y + 180}, {x + 136, y + 150}, 2,
                   Color{240, 240, 245, 255});
    }
  };
  struct Arm {
    const char *name;
    g::RenderTextureType rt;
    bool folded_clear;
    std::vector<double> per_cycle_us;
  };
  std::vector<Arm> arms;
  arms.push_back({"normal, begin+clear_background", load_render_texture(BW, BH), false, {}});
  arms.push_back({"colour-only, begin+clear_background", load_color_only_render_texture(BW, BH), false, {}});
  arms.push_back({"colour-only, begin(clear)", load_color_only_render_texture(BW, BH), true, {}});
  arms.push_back({"normal, begin(clear)", load_render_texture(BW, BH), true, {}});
  auto run = [&](Arm &arm, int n, const std::function<void()> &draw) {
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; i++) {
      if (arm.folded_clear) {
        begin_texture_mode(arm.rt, CLEAR);
      } else {
        begin_texture_mode(arm.rt);
        g::clear_background(CLEAR);
      }
      draw();
      end_texture_mode();
    }
    const auto img = capture_render_texture_rgba(arm.rt); // sync
    const auto t1 = std::chrono::steady_clock::now();
    check(img.has_value() && img->width == BW, "benchmark target read back");
    return std::chrono::duration<double, std::micro>(t1 - t0).count() / n;
  };
  // Two scenes, because they answer different questions: eight
  // rectangles is mostly pass cost, 24 cards is what repaints look like
  // once tessellation has had its say.
  const std::pair<const char *, std::function<void()>> scenes[] = {
      {"8 rectangles", draw_few}, {"24 cards", draw_layer}};
  for (const auto &[label, draw] : scenes) {
    for (auto &arm : arms) {
      arm.per_cycle_us.clear();
      (void)run(arm, 20, draw); // warm pipelines and contexts
    }
    for (int rep = 0; rep < REPS; rep++)
      for (auto &arm : arms) // interleaved, so thermal drift is shared
        arm.per_cycle_us.push_back(run(arm, cycles, draw));
    std::printf("benchmark %s: %dx%d, %d cycles x %d reps, readback sync "
                "included\n", label, BW, BH, cycles, REPS);
    for (auto &arm : arms) {
      auto v = arm.per_cycle_us;
      std::sort(v.begin(), v.end());
      const double median = v[v.size() / 2];
      const double p95 = v[std::min(v.size() - 1, size_t(std::ceil(0.95 * v.size())) - 1)];
      std::printf("  %-40s median %8.1f us/cycle  p95 %8.1f  min %8.1f\n",
                  arm.name, median, p95, v.front());
    }
  }
  for (auto &arm : arms)
    unload_render_texture(arm.rt);

  unload_texture(tex);
  g::shutdown();
  std::printf("color_only_target_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
