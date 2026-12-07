#define FMT_HEADER_ONLY
#include <afterhours/src/graphics.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/offscreen_layer.h>
#include <cassert>
#include <cstdio>
using namespace afterhours;
static int failures = 0;
static void check(bool cond, const char *what) {
  if (!cond) {
    std::printf("  FAIL: %s\n", what);
    ++failures;
  }
}

struct Px {
  int r, g, b, a;
};

static Px px(const RGBACapture &img, int x, int y) {
  const auto i = static_cast<size_t>(y * img.width + x) * 4;
  return {img.pixels[i], img.pixels[i + 1], img.pixels[i + 2], img.pixels[i + 3]};
}

static bool near(Px p, int r, int g, int b) {
  auto d = [](int a, int e) { return a > e + 12 || a + 12 < e; };
  return !d(p.r, r) && !d(p.g, g) && !d(p.b, b);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  assert(graphics::init(config));
  auto outer = load_render_texture(32, 32);
  auto inner = load_render_texture(16, 16);
  begin_texture_mode(outer);
  graphics::clear_background(Color{0, 200, 0, 255});
  {
    TextureModeScope inner_scope(inner);
    graphics::clear_background(Color{0, 0, 220, 255});
  }
  draw_render_texture(inner, 0, 0, Color{255, 255, 255, 255});
  draw_rectangle(RectangleType{24, 24, 4, 4}, Color{240, 220, 0, 255});
  end_texture_mode();
  auto outer_img = capture_render_texture_rgba(outer);
  assert(outer_img);
  check(near(px(*outer_img, 4, 4), 0, 0, 220), "inner content composited into outer at 0,0");
  check(near(px(*outer_img, 20, 4), 0, 200, 0), "outer green survives the nested pass");
  check(near(px(*outer_img, 25, 25), 240, 220, 0), "drawing after inner end resumes outer, not screen");
  OffscreenLayer layer(16, 16);
  layer.begin();
  draw_rectangle(RectangleType{0, 0, 16, 16}, Color{255, 255, 255, 128});
  layer.end();
  auto layer_img = capture_render_texture_rgba(layer.rt);
  assert(layer_img);
  const Px lp = px(*layer_img, 8, 8);
  check(near(lp, 128, 128, 128) && lp.a > 90 && lp.a < 170,
        "translucent draw keeps ~50% alpha in the cleared layer");

  // Re-beginning clears: pixels from the previous occupant survive nowhere
  // outside the new content.
  layer.begin();
  draw_rectangle(RectangleType{0, 0, 4, 4}, Color{0, 200, 0, 255});
  layer.end();
  layer_img = capture_render_texture_rgba(layer.rt);
  assert(layer_img);
  check(near(px(*layer_img, 2, 2), 0, 200, 0), "new layer content drawn");
  const Px stale = px(*layer_img, 12, 12);
  check(stale.r == 0 && stale.g == 0 && stale.b == 0 && stale.a == 0,
        "re-begin clears stale pixels outside the new content");

  // Alpha accumulates across overlapping translucent draws instead of
  // squaring: two half-white draws give ~75% alpha, not ~25%.
  layer.begin();
  check(blend::current() == blend::Mode::CustomSeparate &&
            blend::current_separate() == blend::Separate{},
        "layer draws with separate blend factors");
  draw_rectangle(RectangleType{0, 0, 16, 16}, Color{255, 255, 255, 128});
  draw_rectangle(RectangleType{0, 0, 16, 16}, Color{255, 255, 255, 128});
  layer.end();
  layer_img = capture_render_texture_rgba(layer.rt);
  assert(layer_img);
  const Px accum = px(*layer_img, 8, 8);
  check(near(accum, 192, 192, 192) && accum.a > 170 && accum.a < 215,
        "overlapping translucent draws accumulate alpha");

  // A prior CustomSeparate setting survives a layer begin/end pair.
  const auto multiply = blend::Separate::multiply_preserving_alpha();
  set_blend_mode_separate(multiply);
  layer.begin();
  check(blend::current_separate() == blend::Separate{},
        "layer replaces the prior separate factors while begun");
  layer.end();
  check(blend::current() == blend::Mode::CustomSeparate &&
            blend::current_separate() == multiply,
        "layer end restores the prior CustomSeparate factors");
  set_blend_mode(blend::Mode::Alpha);

  // Guards: a second begin is ignored, resize while begun is refused, and
  // a second end does not pop the outer texture frame.
  check(begin_texture_mode(outer), "outer begin succeeds");
  graphics::clear_background(Color{0, 200, 0, 255});
  layer.begin();
  layer.begin();
  check(layer.active(), "layer is begun");
  draw_rectangle(RectangleType{0, 0, 4, 4}, Color{220, 0, 0, 255});
  layer.resize(8, 8);
  layer.end();
  layer.end();
  check(!layer.active(), "layer is ended");
  draw_rectangle(RectangleType{24, 24, 4, 4}, Color{240, 220, 0, 255});
  end_texture_mode();
  outer_img = capture_render_texture_rgba(outer);
  assert(outer_img);
  check(near(px(*outer_img, 25, 25), 240, 220, 0),
        "extra layer end does not pop the outer frame");
  layer_img = capture_render_texture_rgba(layer.rt);
  assert(layer_img);
  check(layer_img->width == 16, "resize while begun is refused");
  check(near(px(*layer_img, 2, 2), 220, 0, 0),
        "double begin still draws into the layer once");

  // A zero-size layer and an unloaded scope target are inert: neither
  // begins a frame the matching end could pop.
  OffscreenLayer bad(0, 16);
  bad.begin();
  check(!bad.active(), "zero-size layer does not begin");
  bad.end();
  check(begin_texture_mode(outer), "outer begin succeeds again");
  graphics::clear_background(Color{0, 200, 0, 255});
  {
    graphics::RenderTextureType empty{};
    check(!begin_texture_mode(empty), "unloaded target does not begin");
    TextureModeScope scope(empty);
    check(!scope.active(), "scope on an unloaded target is inactive");
  }
  draw_rectangle(RectangleType{24, 24, 4, 4}, Color{240, 220, 0, 255});
  end_texture_mode();
  outer_img = capture_render_texture_rgba(outer);
  assert(outer_img);
  check(near(px(*outer_img, 25, 25), 240, 220, 0),
        "inert scope does not pop the outer frame");

  // Beginning the already-active target counts: two begins need two ends
  // before drawing returns to the screen.
  check(begin_texture_mode(outer), "same-target outer begin succeeds");
  graphics::clear_background(Color{0, 200, 0, 255});
  check(begin_texture_mode(outer), "same-target nested begin succeeds");
  draw_rectangle(RectangleType{0, 0, 4, 4}, Color{220, 0, 0, 255});
  end_texture_mode();
  draw_rectangle(RectangleType{24, 24, 4, 4}, Color{240, 220, 0, 255});
  end_texture_mode();
  outer_img = capture_render_texture_rgba(outer);
  assert(outer_img);
  check(near(px(*outer_img, 2, 2), 220, 0, 0),
        "same-target nested draw lands in the target");
  check(near(px(*outer_img, 25, 25), 240, 220, 0),
        "drawing after one same-target end still targets the texture");
  check(near(px(*outer_img, 20, 4), 0, 200, 0),
        "same-target backdrop survives both ends");

  // Leave the layer holding half-white for the composite check below.
  layer.begin();
  draw_rectangle(RectangleType{0, 0, 16, 16}, Color{255, 255, 255, 128});
  layer.end();

  graphics::begin_frame();
  graphics::clear_background(Color{220, 0, 0, 255});
  // Premultiplied composite: the layer's half-white texel (128,128,128,128)
  // over red gives ~(238,128,128); straight alpha would give ~(174,64,64).
  layer.composite(0, 0);
  // A layer begun and ended inside the frame resumes the frame target:
  // the composite after it must land in the frame texture, not the screen.
  layer.begin();
  draw_rectangle(RectangleType{0, 0, 16, 16}, Color{255, 255, 255, 128});
  layer.end();
  layer.composite(32, 32);
  graphics::end_frame();
  auto &main_rt = graphics::get_render_texture();
  auto main_img = capture_render_texture_rgba(main_rt);
  assert(main_img);
  check(near(px(*main_img, 4, 4), 238, 128, 128),
        "composite blends premultiplied, without darkening");
  check(near(px(*main_img, 25, 25), 220, 0, 0), "main frame has no leak from outer marker");
  check(near(px(*main_img, 36, 36), 238, 128, 128),
        "layer nested in the frame resumes the frame target");
  check(near(px(*main_img, 50, 50), 220, 0, 0),
        "frame backdrop survives the nested layer");
  unload_render_texture(outer);
  unload_render_texture(inner);
  graphics::shutdown();
  if (failures) {
    std::printf("offscreen_layer_test: %d failures\n", failures);
    return 1;
  }
  std::printf("offscreen_layer_test: all passed\n");
  return 0;
}
