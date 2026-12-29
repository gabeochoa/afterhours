// Texture options at creation, honoured on update. The assertions that
// matter are counts, because the gap is CPU nobody can see in a picture:
// a live field builds no mip texels at creation or in sixty updates, a
// mipped texture builds exactly its chain, and an 8x8 edit in a 256
// texture rebuilds tens of texels rather than twenty thousand. The pixels
// then prove the cheap paths still paint the right thing -- a minified
// draw sees the edit, point is nearest, and a repeating texture repeats.

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0, failures = 0;
static void check(bool ok, const char *what) {
  ++checks;
  if (!ok) { ++failures; std::printf("  FAIL: %s\n", what); }
}
static bool near(int a, int b, int tol = 10) { return std::abs(a - b) <= tol; }

static std::vector<uint8_t> solid(int w, int h, int r, int gg, int b) {
  std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
  for (size_t i = 0; i < px.size(); i += 4) {
    px[i] = r; px[i + 1] = gg; px[i + 2] = b; px[i + 3] = 255;
  }
  return px;
}
static void next_frame() { g::begin_drawing(); g::end_drawing(); }

static constexpr int W = 160, H = 120;
struct Px { int r, g, b; };
static Px at(const RGBACapture &c, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return {c.pixels[i], c.pixels[i + 1], c.pixels[i + 2]};
}
template <typename Draw> static RGBACapture frame(Draw &&draw) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  draw_rectangle(RectangleType{0, 0, W, H}, Color{16, 16, 20, 255});
  draw();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  if (!shot) { check(false, "readback"); return RGBACapture{W, H, std::vector<uint8_t>(W * H * 4, 0)}; }
  return *shot;
}
static void blit(TextureType tex, RectangleType src, RectangleType dest) {
  draw_texture_pro(tex, src, dest, Vector2Type{0, 0}, 0.f,
                   Color{255, 255, 255, 255});
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W; cfg.height = H; cfg.title = "texture options test";
  if (!g::init(cfg)) { std::printf("SKIP: headless init failed\n"); return 0; }

  // The backdrop field: stretched, rewritten, never minified.
  {
    auto field = solid(256, 256, 30, 90, 160);
    const auto before = texture_mip_texels_built();
    auto tex = OwnedTexture::from_rgba(field, 256, 256,
                                       TextureOptions::live_field());
    check(tex.valid() && tex.mip_levels() == 1, "a live field has one level");
    check(!tex.options().mipmaps, "and remembers why");
    const auto t0 = std::chrono::steady_clock::now();
    bool updated = true;
    for (int i = 0; i < 60; ++i) {
      field[0] = static_cast<uint8_t>(i);
      updated = tex.update(field) && updated;
      next_frame();
    }
    check(updated, "sixty field updates");
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0).count();
    std::printf("  live field: 60 updates in %.2f ms, mip texels %llu\n", ms,
                static_cast<unsigned long long>(texture_mip_texels_built() - before));
    check(texture_mip_texels_built() == before,
          "sixty updates built no mip texels at all");
    const auto shot = frame([&] { blit(tex.handle, {0, 0, 256, 256}, {0, 0, W, H}); });
    check(near(at(shot, 80, 60).b, 160), "and the field still paints");
  }

  // A mipped texture, its chain, and a small edit in it.
  {
    auto pixels = solid(256, 256, 20, 20, 30);
    const auto before = texture_mip_texels_built();
    auto tex = OwnedTexture::from_rgba(
        pixels, 256, 256,
        TextureOptions{true, TextureFilter::Trilinear, TextureWrap::Clamp});
    check(tex.mip_levels() == 9, "256 texels is nine levels");
#ifdef AFTER_HOURS_SOKOL
    check(texture_mip_texels_built() - before == 21845,
          "the chain is exactly 128^2+64^2+...+1 texels");
#endif
    next_frame();
    const auto edit = solid(64, 64, 240, 180, 40);
    const auto before_rect = texture_mip_texels_built();
    check(tex.update(edit, RectangleType{64, 64, 64, 64}), "rect update");
    const auto rect_texels = texture_mip_texels_built() - before_rect;
    std::printf("  64x64 edit in 256: %llu mip texels (whole chain 21845)\n",
                static_cast<unsigned long long>(rect_texels));
#ifdef AFTER_HOURS_SOKOL
    check(rect_texels > 0 && rect_texels < 2000,
          "a rect update rebuilds the rect, not the texture");
#endif
    next_frame();
    // Minified eight to one, so this reads the chain rather than level zero.
    const auto shot = frame([&] { blit(tex.handle, {0, 0, 256, 256}, {64, 44, 32, 32}); });
    // The edit is the second quarter on both axes: x 72..80, y 52..60.
    std::printf("  minified edit=%d,%d,%d outside=%d,%d,%d\n",
                at(shot, 76, 56).r, at(shot, 76, 56).g, at(shot, 76, 56).b,
                at(shot, 68, 48).r, at(shot, 68, 48).g, at(shot, 68, 48).b);
    check(at(shot, 76, 56).r > 180, "the chain carries the edit");
    check(at(shot, 68, 48).r < 60, "and only the edit");

    // An 8x8 edit, for the number in the PR.
    const auto before_small = texture_mip_texels_built();
    check(tex.update(solid(8, 8, 0, 255, 0), RectangleType{64, 64, 8, 8}),
          "small rect update");
    std::printf("  8x8 edit: %llu mip texels\n",
                static_cast<unsigned long long>(texture_mip_texels_built() - before_small));
#ifdef AFTER_HOURS_SOKOL
    check(texture_mip_texels_built() - before_small < 100,
          "an 8x8 edit costs tens of texels");
#endif
  }

  // Two updates in one frame, then a draw: the second one is the picture.
  {
    auto tex = OwnedTexture::from_rgba(solid(32, 32, 0, 0, 0), 32, 32,
                                       TextureOptions::live_field());
    tex.update(solid(32, 32, 200, 0, 0));
    tex.update(solid(32, 32, 0, 0, 220));
    next_frame();
    const auto shot = frame([&] { blit(tex.handle, {0, 0, 32, 32}, {20, 20, 64, 64}); });
    check(near(at(shot, 50, 50).b, 220) && at(shot, 50, 50).r < 30,
          "a queued update reaches the next frame's draw");
  }

  // Point is nearest, wrap repeats, trilinear without mips is bilinear.
  {
    std::vector<uint8_t> two = {0,0,0,255, 255,255,255,255};
    auto point = OwnedTexture::from_rgba(
        two, 2, 1, TextureOptions{false, TextureFilter::Point, TextureWrap::Clamp});
    auto smooth = OwnedTexture::from_rgba(
        two, 2, 1, TextureOptions{false, TextureFilter::Bilinear, TextureWrap::Clamp});
    const auto shot = frame([&] {
      blit(point.handle, {0, 0, 2, 1}, {0, 0, 80, 40});
      blit(smooth.handle, {0, 0, 2, 1}, {0, 60, 80, 40});
    });
    int point_grey = 0, smooth_grey = 0;
    for (int x = 0; x < 80; ++x) {
      if (at(shot, x, 20).r > 20 && at(shot, x, 20).r < 235) ++point_grey;
      if (at(shot, x, 80).r > 20 && at(shot, x, 80).r < 235) ++smooth_grey;
    }
    std::printf("  grey columns point=%d bilinear=%d\n", point_grey, smooth_grey);
    check(point_grey == 0, "point sampling blends nothing");
    check(smooth_grey > 10, "bilinear blends across the seam");

    auto tile = OwnedTexture::from_rgba(
        solid(16, 16, 220, 120, 30), 16, 16,
        TextureOptions{false, TextureFilter::Point, TextureWrap::Repeat});
    check(tile.options().wrap == TextureWrap::Repeat, "wrap is remembered");
    const auto repeated = frame([&] {
      blit(tile.handle, {0, 0, 64, 16}, {0, 0, 128, 32});
    });
    check(near(at(repeated, 120, 16).r, 220), "a repeating texture repeats");

    auto resolved = OwnedTexture::from_rgba(
        solid(16, 16, 1, 2, 3), 16, 16,
        TextureOptions{false, TextureFilter::Trilinear, TextureWrap::Clamp});
    check(resolved.options().filter == TextureFilter::Bilinear,
          "trilinear without mips resolves to bilinear, not black");
  }

  // The old loaders load trilinear with a chain on both backends now;
  // options are how a caller says otherwise.
  {
    auto tex = OwnedTexture::from_rgba(solid(64, 64, 9, 9, 9), 64, 64);
    check(tex.mip_levels() > 1, "the legacy loader builds the chain");
    check(tex.options().filter == TextureFilter::Trilinear,
          "and remembers the trilinear default");
    tex.set_anisotropy(8);
    check(tex.options().anisotropy == 8, "anisotropy is remembered too");
    tex.set_filter(g::TEXTURE_FILTER_POINT);
    check(tex.options().filter == TextureFilter::Point &&
              tex.options().anisotropy == 1,
          "a later filter call is remembered, anisotropy and all");
    auto field = OwnedTexture::from_rgba(solid(64, 64, 9, 9, 9), 64, 64,
                                         TextureOptions::live_field());
    field.set_anisotropy(16);
    check(field.mip_levels() == 1 && field.anisotropy() == 1,
          "a live field does not grow a chain for anisotropy");
  }

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
