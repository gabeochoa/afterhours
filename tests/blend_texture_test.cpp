#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  ++run;
  if (ok) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static constexpr int W = 860, H = 320;
static const Color BG{16, 24, 38, 255}, INK{235, 240, 248, 255};
static const Color PANEL{38, 86, 110, 255};

template <typename Draw> static std::vector<uint8_t> render(Draw draw) {
  g::begin_frame();
  g::clear_background(BG);
  draw();
  g::end_frame();
  auto shot = capture_render_texture_rgba(g::get_render_texture());
  return shot ? shot->pixels : std::vector<uint8_t>{};
}
static std::array<int, 3> px(const std::vector<uint8_t> &p, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * W + x) * 4;
  return {p[i], p[i + 1], p[i + 2]};
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  auto glow = load_render_texture(140, 140);
  begin_texture_mode(glow);
  g::clear_background(Color{0, 0, 0, 0});
  for (int r = 68; r > 0; r -= 4)
    draw_circle(70, 70, static_cast<float>(r),
                Color{255, 170, 60, static_cast<unsigned char>(30 + (68 - r) * 3)});
  end_texture_mode();
  const RectangleType src{0, 0, 140, -140};
  const RectangleType dest{60, 60, 140, 140};

  auto blit = [&](blend::Mode mode) {
    return render([&] {
      draw_rectangle(RectangleType{40, 40, 180, 180}, PANEL);
      draw_texture_pro(glow.texture, src, dest, Vector2Type{0, 0}, 0.f,
                       Color{255, 255, 255, 200}, mode);
    });
  };
  const auto alpha = blit(blend::Mode::Alpha);
  const auto additive = blit(blend::Mode::Additive);
  const auto multiplied = blit(blend::Mode::Multiplied);
  const auto premultiplied = blit(blend::Mode::AlphaPremultiply);
  const auto a = px(alpha, 130, 130), b = px(additive, 130, 130);
  const auto m = px(multiplied, 130, 130), pre = px(premultiplied, 130, 130);
  std::printf("  centre alpha %d,%d,%d additive %d,%d,%d multiplied %d,%d,%d "
              "premultiply %d,%d,%d panel %d,%d,%d\n",
              a[0], a[1], a[2], b[0], b[1], b[2], m[0], m[1], m[2], pre[0],
              pre[1], pre[2], PANEL.r, PANEL.g, PANEL.b);
  check(b[0] + b[1] > a[0] + a[1], "additive adds light the alpha blit covers");
  check(m[0] + m[1] + m[2] < a[0] + a[1] + a[2], "multiplied darkens");
  check(pre != a, "premultiply is its own answer, not alpha renamed");
  check(px(alpha, 45, 45) == px(additive, 45, 45),
        "outside the texture nothing moved");
  check(blend::current() == blend::Mode::Alpha,
        "the blit restored the mode it found");

  blend::reset_transition_count();
  render([&] {
    draw_texture_pro(glow.texture, src, dest, Vector2Type{0, 0}, 0.f, INK,
                     blend::Mode::Alpha);
  });
  check(blend::transitions_this_frame() == 0,
        "a blit in the active mode costs no state change");
  render([&] {
    draw_texture_pro(glow.texture, src, dest, Vector2Type{0, 0}, 0.f, INK,
                     blend::Mode::Additive);
  });
  check(blend::transitions_this_frame() == 2,
        "one foreign blit is two transitions, in and back out");
  render([&] {
    const blend_scope outer(blend::Mode::Additive);
    draw_texture_pro(glow.texture, src, dest, Vector2Type{0, 0}, 0.f, INK,
                     blend::Mode::Additive);
    draw_texture_pro(glow.texture, src, dest, Vector2Type{0, 0}, 0.f, INK,
                     blend::Mode::Additive);
  });
  check(blend::transitions_this_frame() == 4,
        "matching blits inside a scope are free; the scope itself is the pair");

  const auto separate = render([&] {
    draw_rectangle(RectangleType{40, 40, 180, 180}, PANEL);
    draw_texture_pro(glow.texture, src, dest, Vector2Type{0, 0}, 0.f,
                     Color{255, 255, 255, 200},
                     blend::Separate::multiply_preserving_alpha());
  });
  check(px(separate, 130, 130) != a, "a Separate blit names its own factors");
  check(blend::current() == blend::Mode::Alpha, "and restores Alpha");

  const std::pair<const char *, blend::Mode> modes[] = {
      {"Alpha", blend::Mode::Alpha},
      {"Additive", blend::Mode::Additive},
      {"Multiplied", blend::Mode::Multiplied},
      {"AlphaPremultiply", blend::Mode::AlphaPremultiply}};
  const auto scene = render([&] {
    draw_text("one glow texture, blitted per-draw in a named blend mode", 40,
              26, 24, INK);
    float x = 40;
    for (const auto &[name, mode] : modes) {
      draw_rectangle_rounded(RectangleType{x, 80, 180, 180}, 0.12f, 8, PANEL);
      draw_texture_pro(glow.texture, src, RectangleType{x + 20, 100, 140, 140},
                       Vector2Type{0, 0}, 0.f, Color{255, 255, 255, 200}, mode);
      draw_text(name, x + 12, 278, 20, INK);
      x += 205;
    }
  });
  check(!scene.empty(), "scene rendered");
  if (const char *dir = std::getenv("SHOT_DIR")) {
    std::filesystem::create_directories(dir);
    raylib::Image img{const_cast<uint8_t *>(scene.data()), W, H, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    raylib::ExportImage(img, (std::filesystem::path(dir) /
                              "puzzle-blend-texture.png").string().c_str());
  }
  unload_render_texture(glow);
  g::shutdown();
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
