// Glass over a backdrop that is still being drawn. The backdrop is a hard
// black/white edge on purpose: sharp outside the card, spread inside it,
// and spread further at radius 40 without the five taps showing as ghosts.
// Both renderers, a bright object outside the card bleeding in, tint and
// saturation, glass inside a rounded clip, BlurPass without its old clamp,
// and a supersampled frame.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/effects.h>
#include <afterhours/src/plugins/files.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
namespace g = afterhours::graphics;

static int checks = 0, failures = 0;
static void check(bool ok, const char *what) {
  ++checks;
  if (!ok) { ++failures; std::printf("  FAIL: %s\n", what); }
}
static constexpr int W = 360, H = 260;
struct Px { int r, g, b; };
static Px at(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2]};
}
static bool near(int a, int b, int tol = 14) { return std::abs(a - b) <= tol; }
static bool is(Px p, int r, int gg, int b) {
  return near(p.r, r) && near(p.g, gg) && near(p.b, b);
}
static RGBACapture finish(graphics::RenderTextureType &rt) {
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  if (!shot) {
    check(false, "readback");
    return RGBACapture{W, H, std::vector<uint8_t>(W * H * 4, 0)};
  }
  return *shot;
}
static void edge_backdrop() {
  g::clear_background(Color{18, 22, 42, 255});
  draw_rectangle(RectangleType{180, 0, 180, H}, Color{238, 240, 246, 255});
  draw_circle(92, 218, 42, Color{220, 90, 65, 255});
  draw_circle(292, 42, 36, Color{35, 170, 160, 255});
}

template <typename Renderer>
static RGBACapture scene(bool screenshot = false) {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();
  auto card = div(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(240), pixels(180)})
          .with_absolute_position(60, 40)
          .with_transparent_bg()
          .with_rounded_corners(std::bitset<4>().set())
          .with_corner_radius(28)
          .with_backdrop_blur(14.f, Color{255, 255, 255, 28}, 1.2f)
          .with_skip_grid_snap(true));
  div(h.context(), mk(card.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(92), pixels(18)})
          .with_absolute_position(24, 24)
          .with_custom_background(Color{225, 70, 55, 255})
          .with_corner_radius(0)
          .with_skip_grid_snap(true));
  h.layout_only();
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  edge_backdrop();
  Renderer renderer;
  renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  end_texture_mode();
  if (screenshot)
    if (const char *dir = std::getenv("AH_SHOT_DIR")) {
      std::filesystem::create_directories(dir);
      capture_render_texture(rt, std::filesystem::path(dir) / "backdrop_blur.png");
    }
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  if (!shot) {
    check(false, "UI readback");
    return RGBACapture{W, H, std::vector<uint8_t>(W * H * 4, 0)};
  }
  return *shot;
}

static void judge(const RGBACapture &shot, const char *name) {
  std::printf("  %s corner=%d,%d,%d dark=%d,%d,%d edge=%d,%d,%d "
              "bright=%d,%d,%d child=%d,%d,%d outside=%d/%d\n",
              name, at(shot, 64, 44).r, at(shot, 64, 44).g, at(shot, 64, 44).b,
              at(shot, 168, 150).r, at(shot, 168, 150).g, at(shot, 168, 150).b,
              at(shot, 180, 150).r, at(shot, 180, 150).g, at(shot, 180, 150).b,
              at(shot, 192, 150).r, at(shot, 192, 150).g, at(shot, 192, 150).b,
              at(shot, 110, 72).r, at(shot, 110, 72).g, at(shot, 110, 72).b,
              at(shot, 176, 20).r, at(shot, 184, 20).r);
  check(is(at(shot, 64, 44), 18, 22, 42), "the corner is sharp backdrop");
  check(at(shot, 168, 150).r > 45, "the dark side gains light inside");
  check(at(shot, 192, 150).r < 235, "the bright side loses it");
  check(at(shot, 180, 150).r > 90 && at(shot, 180, 150).r < 180,
        "and the edge itself is neither side");
  check(is(at(shot, 110, 72), 225, 70, 55), "content over glass stays sharp");
  check(at(shot, 176, 20).r < 40 && at(shot, 184, 20).r > 215,
        "the backdrop outside the card is untouched");
}

static RGBACapture direct_edge(float radius) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  g::clear_background(Color{0, 0, 0, 255});
  draw_rectangle(RectangleType{180, 0, 180, H}, Color{255, 255, 255, 255});
  check(draw_backdrop_blur(
            RoundedClipShape{RectangleType{60, 40, 240, 180}, 28,
                             std::bitset<4>().set(), 16},
            BackdropBlur{radius}),
        "direct glass draws");
  return finish(rt);
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W; cfg.height = H; cfg.title = "backdrop blur test";
  cfg.hidpi = true;
  if (!g::init(cfg)) { std::printf("SKIP: headless init failed\n"); return 0; }
  files::init("backdrop_blur_test",
              std::filesystem::exists("../resources") ? "../resources"
                                                      : "resources");

  judge(scene<RenderImm<ui_test::TestInputAction>>(true), "immediate");
  const size_t targets = backdrop_blur_target_count();
  judge(scene<RenderBatched<ui_test::TestInputAction>>(), "batched");
  check(backdrop_blur_target_count() == targets,
        "the second frame created no scratch target");

  const auto small = direct_edge(12.f);
  const auto large = direct_edge(40.f);
  int step = 0;
  bool monotonic = true;
  for (int x = 70; x < 295; ++x) {
    step = std::max(step, std::abs(at(large, x, 130).r - at(large, x - 1, 130).r));
    monotonic = monotonic && at(large, x, 130).r + 2 >= at(large, x - 1, 130).r;
  }
  std::printf("  radius12 dark=%d edge=%d bright=%d | radius40 dark=%d "
              "edge=%d bright=%d step=%d\n",
              at(small, 160, 130).r, at(small, 180, 130).r,
              at(small, 200, 130).r, at(large, 160, 130).r,
              at(large, 180, 130).r, at(large, 200, 130).r, step);
  check(at(large, 160, 130).r > at(small, 160, 130).r + 25,
        "radius 40 spreads further than radius 12");
  check(step < 14 && monotonic, "and its taps do not show as ghosts");
  check(at(large, 64, 44).r == 0, "a large radius still respects the corner");

  // Padding, tint and saturation.
  {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(Color{0, 0, 0, 255});
    draw_rectangle(RectangleType{0, 0, 60, H}, Color{255, 255, 255, 255});
    draw_backdrop_blur(RoundedClipShape{RectangleType{60, 40, 150, 150}, 20,
                                        std::bitset<4>().set(), 16},
                       BackdropBlur{18.f});
    const auto shot = finish(rt);
    std::printf("  bleed inside=%d far=%d\n", at(shot, 68, 115).r,
                at(shot, 170, 115).r);
    check(at(shot, 68, 115).r > 35,
          "a bright object outside the card bleeds into it");
    check(at(shot, 170, 115).r < 15, "and only as far as the radius");
  }
  {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(Color{210, 35, 25, 255});
    draw_backdrop_blur(RoundedClipShape{RectangleType{40, 35, 120, 110}, 20,
                                        std::bitset<4>().set(), 16},
                       BackdropBlur{12.f, Color{255, 255, 255, 0}, 0.f});
    draw_rectangle(RectangleType{200, 0, 160, H}, Color{0, 0, 0, 255});
    draw_backdrop_blur(RoundedClipShape{RectangleType{215, 35, 110, 110}, 20,
                                        std::bitset<4>().set(), 16},
                       BackdropBlur{12.f, Color{255, 255, 255, 128}, 1.f});
    const auto shot = finish(rt);
    std::printf("  desaturated=%d,%d,%d tinted=%d,%d,%d\n",
                at(shot, 100, 90).r, at(shot, 100, 90).g, at(shot, 100, 90).b,
                at(shot, 270, 90).r, at(shot, 270, 90).g, at(shot, 270, 90).b);
    check(std::abs(at(shot, 100, 90).r - at(shot, 100, 90).g) < 5 &&
              at(shot, 100, 90).r > 45,
          "saturation 0 is grey, not black");
    check(near(at(shot, 270, 90).r, 128, 8), "the tint is laid over the blur");
  }

  // Glass inside a clipped subtree blurs that subtree.
  {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(Color{24, 28, 52, 255});
    with_rounded_clip(
        RoundedClipShape{RectangleType{35, 30, 290, 200}, 30,
                         std::bitset<4>().set(), 16},
        [] {
          draw_rectangle(RectangleType{35, 30, 145, 200}, Color{0, 0, 0, 255});
          draw_rectangle(RectangleType{180, 30, 145, 200},
                         Color{255, 255, 255, 255});
          draw_backdrop_blur(
              RoundedClipShape{RectangleType{80, 65, 200, 130}, 24,
                               std::bitset<4>().set(), 16},
              BackdropBlur{16.f});
        });
    const auto shot = finish(rt);
    check(at(shot, 172, 130).r > 25 && at(shot, 188, 130).r < 235,
          "glass inside a clip blurs the clip's content");
    check(is(at(shot, 39, 34), 24, 28, 52), "with the outer corner still cut");
  }

  // An ancestor rectangle, and a card halfway through a fade.
  {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(Color{0, 0, 0, 255});
    draw_rectangle(RectangleType{180, 0, 180, H}, Color{255, 255, 255, 255});
    begin_scissor_mode(150, 0, 210, H);
    draw_backdrop_blur(RoundedClipShape{RectangleType{60, 40, 240, 180}, 28,
                                        std::bitset<4>().set(), 16},
                       BackdropBlur{20.f}, 0.5f);
    end_scissor_mode();
    const auto shot = finish(rt);
    check(at(shot, 140, 130).r == 0,
          "an ancestor rectangle still cuts the glass");
    check(at(shot, 170, 130).r > 10 && at(shot, 170, 130).r < 70,
          "and half opacity is halfway to sharp");
  }

  // BlurPass, without the clamp and on the frame being drawn.
  {
    effects::BlurPass pass;
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(Color{0, 0, 0, 255});
    draw_rectangle(RectangleType{180, 0, 180, H}, Color{255, 255, 255, 255});
    end_texture_mode();
    pass.apply(rt, RectangleType{60, 40, 240, 180}, 40.f);
    const auto shot = finish(rt);
    check(at(shot, 160, 130).r > 35 && at(shot, 200, 130).r < 230,
          "BlurPass::apply reaches radius 40");

    auto screen = load_render_texture(W, H);
    begin_texture_mode(screen);
    g::clear_background(Color{0, 0, 0, 255});
    draw_rectangle(RectangleType{180, 0, 180, H}, Color{255, 255, 255, 255});
    pass.apply_screen(RectangleType{60, 40, 240, 180}, 20.f, 1.f,
                      Vector2Type{W, H});
    const auto applied = finish(screen);
    check(at(applied, 170, 130).r > 25,
          "apply_screen blurs the active readable target");
  }

  // A supersampled frame, and drawing after the detour.
  {
    g::begin_frame();
    g::clear_background(Color{0, 0, 0, 255});
    draw_rectangle(RectangleType{180, 0, 180, H}, Color{255, 255, 255, 255});
    draw_backdrop_blur(RoundedClipShape{RectangleType{60, 40, 240, 180}, 28,
                                        std::bitset<4>().set(), 16},
                       BackdropBlur{16.f});
    draw_rectangle(RectangleType{300, 220, 42, 30}, Color{235, 180, 65, 255});
    g::end_frame();
    auto shot = capture_render_texture_rgba(g::get_render_texture());
    check(shot && shot->width == W * 2, "the frame really is 2x");
    if (shot && shot->width == W * 2) {
      std::printf("  hidpi dark=%d edge=%d after=%d,%d,%d\n",
                  at(*shot, 344, 260).r, at(*shot, 360, 260).r,
                  at(*shot, 640, 470).r, at(*shot, 640, 470).g,
                  at(*shot, 640, 470).b);
      check(at(*shot, 344, 260).r > 25, "2x glass blurs at device resolution");
      check(is(at(*shot, 640, 470), 235, 180, 65),
            "and the frame is logical again after it");
    }
  }

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
