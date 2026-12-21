// A card clips its content to its own corners, in both renderers. The
// content reaches every edge on purpose -- that is the case a rectangle
// scissor gets wrong -- and the backdrop is striped, so a corner painted
// back over the content afterwards would have to guess which stripe it
// was. Nested cards, a descendant asking for a layer above the world, a
// hit test in the corner nobody can see, and a picture in a rounded box.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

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
static bool near(int a, int b, int tol = 14) { return std::abs(a - b) <= tol; }
static constexpr int W = 360, H = 260;
struct Px { int r, g, b; };
static Px at(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2]};
}
static bool is(Px p, int r, int gg, int b) {
  return near(p.r, r) && near(p.g, gg) && near(p.b, b);
}

static ComponentConfig box(float x, float y, float w, float h, Color colour) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_custom_background(colour)
      .with_corner_radius(0)
      .with_skip_grid_snap(true);
}

template <typename Renderer>
static RGBACapture scene(const char *name, bool screenshot = false) {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();

  // The card, its content edge to edge, a nested card, and a sibling that
  // overlaps it from a lower layer than the content asked for.
  auto card = div(h.context(), mk(h.root(), 0),
                  box(40, 30, 220, 170, Color{24, 28, 40, 255})
                      .with_rounded_corners(std::bitset<4>(0b1111))
                      .with_corner_radius(28)
                      .with_overflow(Overflow::Hidden));
  auto content = div(
      h.context(), mk(card.ent(), 0),
      box(0, 0, 220, 170, Color{20, 150, 140, 255})
          .with_render_layer(50)
          .with_on_draw_fg([](RectangleType r) {
            for (int i = 0; i < 7; ++i)
              draw_rectangle(RectangleType{r.x, r.y + i * 26.f, r.width, 12},
                             i % 2 ? Color{16, 90, 120, 255}
                                   : Color{240, 180, 70, 255});
          }));
  auto inner = div(h.context(), mk(card.ent(), 1),
                   box(120, 86, 84, 64, Color{30, 34, 52, 255})
                       .with_rounded_corners(std::bitset<4>(0b1111))
                       .with_corner_radius(18)
                       .with_render_layer(60)
                       .with_overflow(Overflow::Hidden));
  div(h.context(), mk(inner.ent(), 0),
      box(0, 0, 84, 64, Color{220, 80, 60, 255}));
  div(h.context(), mk(h.root(), 1),
      box(220, 160, 90, 60, Color{120, 70, 200, 255}).with_render_layer(5));

  h.layout_only();
  const auto card_rect = card.ent().template get<UIComponent>().rect();
  const auto content_rect = content.ent().template get<UIComponent>().rect();
  const auto inner_rect = inner.ent().template get<UIComponent>().rect();
  std::printf("  %s card %.0f,%.0f %.0fx%.0f content %.0f,%.0f inner %.0f,%.0f\n",
              name, card_rect.x, card_rect.y, card_rect.width,
              card_rect.height, content_rect.x, content_rect.y, inner_rect.x,
              inner_rect.y);

  // A corner nobody can see is not clickable; the edge beside it is.
  const auto &cmp = content.ent().template get<UIComponent>();
  check(!ui::detail::point_in_hit_rect(content.ent(), cmp, {44.f, 34.f}),
        "the cut corner does not take a press");
  check(ui::detail::point_in_hit_rect(content.ent(), cmp, {150.f, 34.f}),
        "the top edge does");

  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  for (int x = 0; x < W; x += 18)
    draw_rectangle(RectangleType{static_cast<float>(x), 0, 18, H},
                   (x / 18) % 2 ? Color{34, 38, 62, 255}
                                : Color{52, 44, 86, 255});
  Renderer renderer;
  renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  end_texture_mode();
  if (screenshot)
    if (const char *dir = std::getenv("AH_SHOT_DIR")) {
      std::filesystem::create_directories(dir);
      capture_render_texture(rt, std::filesystem::path(dir) / "rounded_clip.png");
    }
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  if (!shot) {
    check(false, "readback");
    return RGBACapture{W, H, std::vector<uint8_t>(W * H * 4, 0)};
  }
  return *shot;
}

template <typename Renderer>
static RGBACapture auto_scroll_scene() {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0),
                  box(50, 40, 170, 115, Color{24, 28, 40, 255})
                      .with_rounded_corners(std::bitset<4>().set())
                      .with_corner_radius(26)
                      .with_overflow(Overflow::Auto, Axis::Y));
  div(h.context(), mk(card.ent(), 0),
      box(0, 0, 170, 240, Color{225, 145, 45, 255}));
  h.layout_only();
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  draw_rectangle(RectangleType{0, 0, W, H}, Color{28, 32, 56, 255});
  Renderer renderer;
  renderer.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  if (!shot) {
    check(false, "auto-scroll readback");
    return RGBACapture{W, H, std::vector<uint8_t>(W * H * 4, 0)};
  }
  return *shot;
}

static void judge(const RGBACapture &shot, const char *name) {
  std::printf("  %s corner=%d,%d,%d edge=%d,%d,%d inner-corner=%d,%d,%d "
              "inner=%d,%d,%d sibling=%d,%d,%d\n",
              name, at(shot, 43, 33).r, at(shot, 43, 33).g, at(shot, 43, 33).b,
              at(shot, 150, 34).r, at(shot, 150, 34).g, at(shot, 150, 34).b,
              at(shot, 163, 119).r, at(shot, 163, 119).g, at(shot, 163, 119).b,
              at(shot, 200, 150).r, at(shot, 200, 150).g, at(shot, 200, 150).b,
              at(shot, 240, 180).r, at(shot, 240, 180).g, at(shot, 240, 180).b);
  // Backdrop stripe, not content and not the card's own fill.
  check(at(shot, 43, 33).g < 70 && at(shot, 43, 33).r < 80,
        "the corner is the backdrop that was already there");
  check(at(shot, 257, 33).g < 70, "and the other top corner");
  check(at(shot, 43, 197).g < 70, "and the bottom one");
  check(is(at(shot, 150, 34), 240, 180, 70),
        "content reaches the top edge between the corners");
  check(at(shot, 50, 38).r > 120,
        "and the diagonal inside the curve is content, not a chamfer");
  check(!is(at(shot, 163, 119), 220, 80, 60),
        "a nested card cuts its own corners");
  check(is(at(shot, 200, 150), 220, 80, 60), "with its content inside");
  check(is(at(shot, 240, 180), 120, 70, 200),
        "a descendant's render layer does not escape its card");
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W; cfg.height = H; cfg.title = "rounded clip test";
  // The frame is 2x throughout: ordinary targets below must stay in their
  // own pixels, and the frame at the end must come back logical.
  cfg.hidpi = true;
  if (!g::init(cfg)) { std::printf("SKIP: headless init failed\n"); return 0; }

  judge(scene<RenderImm<ui_test::TestInputAction>>("immediate", true),
        "immediate");
  const size_t targets = rounded_clip_target_count();
  judge(scene<RenderBatched<ui_test::TestInputAction>>("batched"), "batched");
  check(rounded_clip_target_count() == targets,
        "the second frame created no clip target");

  for (const auto &shot :
       {auto_scroll_scene<RenderImm<ui_test::TestInputAction>>(),
        auto_scroll_scene<RenderBatched<ui_test::TestInputAction>>()}) {
    check(at(shot, 54, 44).r < 80,
          "an auto-overflow view that scrolls cuts its corners");
    check(is(at(shot, 130, 45), 225, 145, 45),
          "with the scrolled content at its edge");
    check(at(shot, 130, 170).r < 80,
          "and nothing below the viewport");
  }

  // Top corners only: the bottom stays square, which is a tab strip.
  {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(Color{0, 0, 0, 255});
    draw_rectangle(RectangleType{0, 0, W, H}, Color{30, 34, 54, 255});
    with_rounded_clip(
        RoundedClipShape{RectangleType{60, 40, 160, 110}, 30,
                         std::bitset<4>(0b1100), 12},
        [] {
          draw_rectangle(RectangleType{40, 20, 220, 170},
                         Color{230, 160, 60, 255});
        });
    end_texture_mode();
    auto shot = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    if (shot)
      std::printf("  tab corner=%d,%d,%d bed=%d,%d,%d\n", at(*shot,63,43).r,
                  at(*shot,63,43).g, at(*shot,63,43).b, at(*shot,10,10).r,
                  at(*shot,10,10).g, at(*shot,10,10).b);
    check(shot && is(at(*shot, 63, 43), 30, 34, 54),
          "a rounded top corner is the backdrop still in the batch");
    check(shot && is(at(*shot, 63, 147), 230, 160, 60),
          "a square bottom corner is not");
  }

  // A picture in a rounded box, the smaller piece the gap asked for.
  {
    std::vector<uint8_t> pixels(64 * 64 * 4);
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 64; ++x) {
        const size_t i = (static_cast<size_t>(y) * 64 + x) * 4;
        pixels[i] = static_cast<uint8_t>(x * 4);
        pixels[i + 1] = static_cast<uint8_t>(y * 4);
        pixels[i + 2] = 160;
        pixels[i + 3] = 255;
      }
    auto tex = OwnedTexture::from_rgba(pixels, 64, 64);
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    draw_rectangle(RectangleType{0, 0, W, H}, Color{24, 26, 38, 255});
    check(draw_texture_rounded(tex.handle, RectangleType{0, 0, 64, 64},
                               RectangleType{50, 40, 160, 160}, 36,
                               std::bitset<4>().set(),
                               Color{255, 255, 255, 255}),
          "a rounded texture draws");
    end_texture_mode();
    auto shot = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    if (shot)
      std::printf("  picture corner=%d,%d,%d left=%d,%d,%d right=%d,%d,%d "
                  "bottom=%d,%d,%d\n",
                  at(*shot,54,44).r,at(*shot,54,44).g,at(*shot,54,44).b,
                  at(*shot,70,120).r,at(*shot,70,120).g,at(*shot,70,120).b,
                  at(*shot,190,120).r,at(*shot,190,120).g,at(*shot,190,120).b,
                  at(*shot,130,185).r,at(*shot,130,185).g,at(*shot,130,185).b);
    check(shot && at(*shot, 54, 44).b < 70, "its corner is cut");
    check(shot && at(*shot, 190, 120).r > 180 && at(*shot, 70, 120).r < 70,
          "and the picture still runs the right way across");
    check(shot && at(*shot, 130, 185).g > 180,
          "and the right way down");
  }

  // The rectangle the caller already had still applies, and translucent
  // content is composited once, not squared.
  {
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 100, 255});
    begin_scissor_mode(110, 0, 220, H);
    with_rounded_clip(
        RoundedClipShape{RectangleType{60.5f, 40.5f, 170, 115}, 30,
                         std::bitset<4>().set(), 16},
        [] {
          draw_rectangle(RectangleType{40, 20, 230, 170},
                         Color{200, 40, 20, 128});
        });
    end_scissor_mode();
    end_texture_mode();
    auto shot = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    if (shot)
      std::printf("  scissored translucent left=%d,%d,%d inside=%d,%d,%d\n",
                  at(*shot, 90, 100).r, at(*shot, 90, 100).g,
                  at(*shot, 90, 100).b, at(*shot, 160, 100).r,
                  at(*shot, 160, 100).g, at(*shot, 160, 100).b);
    check(shot && is(at(*shot, 90, 100), 0, 0, 100),
          "an ancestor rectangle still cuts the rounded composite");
    check(shot && near(at(*shot, 160, 100).r, 100, 8) &&
              near(at(*shot, 160, 100).b, 60, 8),
          "half-transparent content stays half-transparent");
  }

  // Text alone in the target, which is a transcript: the card's fill is
  // outside the clip, so the glyphs have to carry their own alpha.
  {
    const char *face =
        std::filesystem::exists("../src/assets/fonts/Roboto-Regular.ttf")
            ? "../src/assets/fonts/Roboto-Regular.ttf"
            : "src/assets/fonts/Roboto-Regular.ttf";
    const auto font = load_font_from_file(face, 54);
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    g::clear_background(Color{225, 228, 238, 255});
    with_rounded_clip(
        RoundedClipShape{RectangleType{45, 35, 260, 150}, 26,
                         std::bitset<4>().set(), 16},
        [&] {
          draw_text_ex(font, "MMMM", Vector2Type{70, 65}, 54,
                       1, Color{15, 18, 30, 255});
        });
    end_texture_mode();
    auto shot = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    int dark = 0;
    if (shot)
      for (int y = 40; y < 180; ++y)
        for (int x = 50; x < 300; ++x)
          if (at(*shot, x, y).r < 90)
            ++dark;
    if (shot)
      std::printf("  clipped text dark pixels=%d bed=%d,%d,%d in=%d,%d,%d\n",
                  dark, at(*shot,10,10).r,at(*shot,10,10).g,at(*shot,10,10).b,
                  at(*shot,100,100).r,at(*shot,100,100).g,at(*shot,100,100).b);
    check(dark > 400 && dark < 12000, "clipped text composites with its alpha");
  }

  // A supersampled frame: the target is made at device resolution, and
  // drawing after the detour is logical again.
  {
    g::begin_frame();
    g::clear_background(Color{26, 30, 52, 255});
    with_rounded_clip(
        RoundedClipShape{RectangleType{40, 30, 130, 95}, 24,
                         std::bitset<4>().set(), 16},
        [] {
          draw_rectangle(RectangleType{30, 20, 160, 120},
                         Color{35, 170, 145, 255});
        });
    draw_rectangle(RectangleType{300, 205, 42, 38}, Color{235, 180, 65, 255});
    g::end_frame();
    auto shot = capture_render_texture_rgba(g::get_render_texture());
    check(shot && shot->width == W * 2 && shot->height == H * 2,
          "the frame really is 2x");
    if (shot && shot->width == W * 2) {
      std::printf("  hidpi bed=%d,%d,%d corner=%d,%d,%d inside=%d,%d,%d after=%d,%d,%d\n",
                  at(*shot, 20, 20).r, at(*shot, 20, 20).g,
                  at(*shot, 20, 20).b, at(*shot, 86, 66).r,
                  at(*shot, 86, 66).g,
                  at(*shot, 86, 66).b, at(*shot, 200, 150).r,
                  at(*shot, 200, 150).g, at(*shot, 200, 150).b,
                  at(*shot, 640, 450).r, at(*shot, 640, 450).g,
                  at(*shot, 640, 450).b);
      check(is(at(*shot, 86, 66), 26, 30, 52), "the 2x corner is the bed");
      check(is(at(*shot, 200, 150), 35, 170, 145), "the 2x content is there");
      check(is(at(*shot, 640, 450), 235, 180, 65),
            "and the frame is logical again after the detour");
    }
  }

  // Geometry and hit test are the same shape.
  check(rounded_rect::contains(RectangleType{0, 0, 100, 80}, 20,
                               std::bitset<4>().set(), 50, 2),
        "edge inside");
  check(!rounded_rect::contains(RectangleType{0, 0, 100, 80}, 20,
                                std::bitset<4>().set(), 3, 3),
        "corner outside");
  check(rounded_rect::contains(RectangleType{0, 0, 100, 80}, 20,
                               std::bitset<4>(0b1100), 3, 77),
        "square corner inside");

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
