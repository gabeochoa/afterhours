// texture_sampling_test.cpp
// Hanabi #14, residue. The mip chain already shipped and trilinear was
// reachable, but load_texture defaulted to the nearest mip level and there
// was no anisotropy anywhere in src/. This suite builds twice, once per
// GPU backend, because the interesting failures are different on each: sokol
// mapped POINT to a linear sampler, and raylib left a fresh texture
// point-sampled with one mip level while its ANISOTROPIC enum cases don't
// touch the min or mag filter at all.
//
// On what the pixels here can actually show. Anisotropy only bites when a
// pixel's footprint in the texture is stretched along one axis, so a head-on
// minification proves mips and trilinear and says nothing about anisotropy.
// The squashed quad below is the honest version of the oblique case: drawing
// a 512x512 atlas into 512x32 gives every pixel a footprint one texel wide
// and sixteen tall, which is exactly the shape a receding floor produces,
// without needing a camera to arrange it. Isotropic filtering has to pick
// one mip level for that footprint and picks the coarse one, so vertical
// detail survives by throwing horizontal detail away. Anisotropy samples
// along the long axis and keeps both.
//
// The atlas is built to make that measurable rather than visible-only: fine
// vertical stripes, so horizontal detail is the thing at stake, over a slow
// vertical ramp that has to come through either way.

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/texture_sampling.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static constexpr int W = 512;
static constexpr int H = 256;
static constexpr int kAtlas = 512;

// Vertical stripes four texels wide, black and white, with a vertical ramp
// in green. Squashed 16:1 vertically, the stripes are what isotropic
// filtering loses and the ramp is what proves the right rows were sampled.
static std::vector<uint8_t> striped_atlas() {
  std::vector<uint8_t> px(static_cast<size_t>(kAtlas) * kAtlas * 4);
  for (int y = 0; y < kAtlas; y++)
    for (int x = 0; x < kAtlas; x++) {
      uint8_t *p = &px[(static_cast<size_t>(y) * kAtlas + x) * 4];
      p[0] = ((x / 4) % 2) ? 255 : 0;
      p[1] = static_cast<uint8_t>(y * 255 / (kAtlas - 1));
      p[2] = p[0];
      p[3] = 255;
    }
  return px;
}

template <typename Draw> static std::vector<uint8_t> render(Draw draw) {
#ifdef AFTER_HOURS_SOKOL
  g::begin_drawing();
  draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 0, 255});
  draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 0, 255});
  draw();
  g::end_drawing();
  auto shot = capture_render_texture_rgba(g::metal_detail::g_headless_rt);
#else
  g::begin_frame();
  g::clear_background(Color{0, 0, 0, 255});
  draw();
  g::end_frame();
  auto shot = capture_render_texture_rgba(g::get_render_texture());
#endif
  return shot ? shot->pixels : std::vector<uint8_t>{};
}

static int channel(const std::vector<uint8_t> &px, int x, int y, int c) {
  if (px.size() != static_cast<size_t>(W) * H * 4) return -1;
  return px[(static_cast<size_t>(y) * W + x) * 4 + c];
}

// How much horizontal detail survived on one scanline: the spread between
// the darkest and brightest red, and how often the stripes change sign.
// Spread alone could come from a single edge; crossings say the stripes are
// still stripes.
static void stripe_detail(const std::vector<uint8_t> &px, int y, int &spread,
                          int &crossings) {
  int lo = 255, hi = 0;
  crossings = 0;
  int previous = channel(px, 8, y, 0);
  for (int x = 8; x < W - 8; x++) {
    const int v = channel(px, x, y, 0);
    lo = std::min(lo, v);
    hi = std::max(hi, v);
    if ((previous < 128) != (v < 128)) crossings++;
    previous = v;
  }
  spread = hi - lo;
}

static std::vector<uint8_t> squashed(TextureType tex, int filter = -1) {
  return render([&] {
    draw_texture_pro(tex, RectangleType{0, 0, kAtlas, kAtlas},
                     RectangleType{0, 0, W, 32}, Vector2Type{0, 0}, 0.f,
                     Color{255, 255, 255, 255}, filter);
  });
}

int main() {
  // The policy on its own first, since it's what four backends share.
  using namespace sampling;
  check(clamp_anisotropy(0) == 1 && clamp_anisotropy(-8) == 1 &&
            clamp_anisotropy(8) == 8 && clamp_anisotropy(64) == 16,
        "#14 anisotropy clamps to 1..16");
  check(from_filter(3) == State{kFilterTrilinear, 4} &&
            from_filter(4) == State{kFilterTrilinear, 8} &&
            from_filter(5) == State{kFilterTrilinear, 16},
        "#14 raylib's anisotropic filter names resolve into a state");
  check(with_anisotropy({kFilterPoint, 1}, 8) == State{kFilterTrilinear, 8},
        "#14 asking for anisotropy promotes the filter");
  check(with_filter({kFilterTrilinear, 8}, kFilterTrilinear) ==
                State{kFilterTrilinear, 8} &&
            with_filter({kFilterTrilinear, 8}, kFilterBilinear) ==
                State{kFilterBilinear, 1} &&
            with_filter({kFilterTrilinear, 8}, kFilterPoint) ==
                State{kFilterPoint, 1},
        "#14 a filter change keeps anisotropy only where it can live");
  check(with_anisotropy({kFilterTrilinear, 8}, 1) == State{kFilterTrilinear, 1},
        "#14 turning anisotropy off leaves the filter alone");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "texture sampling test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed (no GPU available)\n");
    return 0;
  }

  const auto atlas = striped_atlas();
  TextureType tex = load_texture_from_rgba(atlas.data(), kAtlas, kAtlas);
#ifdef AFTER_HOURS_SOKOL
  check(tex.img_id != 0, "#14 the atlas uploads");
  check(sg_query_image_desc({tex.img_id}).num_mipmaps > 1,
        "#14 and carries a mip chain");
#else
  check(tex.id != 0, "#14 the atlas uploads");
  check(tex.mipmaps > 1, "#14 and carries a mip chain");
#endif
  check(texture_filter(tex) == TEXTURE_FILTER_TRILINEAR &&
            texture_anisotropy(tex) == 1,
        "#14 a loaded texture defaults to trilinear, anisotropy off");

  // Isotropic first: the stripes wash out, because one mip level has to serve
  // a footprint sixteen times taller than it is wide.
  int iso_spread = 0, iso_cross = 0;
  auto iso = squashed(tex);
  stripe_detail(iso, 16, iso_spread, iso_cross);

  set_texture_anisotropy(tex, 16);
  check(texture_anisotropy(tex) == 16 &&
            texture_filter(tex) == TEXTURE_FILTER_TRILINEAR,
        "#14 anisotropy lands on the texture");
  int aniso_spread = 0, aniso_cross = 0;
  auto aniso = squashed(tex);
  stripe_detail(aniso, 16, aniso_spread, aniso_cross);
  std::printf("  512x512 into 512x32: isotropic spread %d crossings %d, "
              "16x anisotropy spread %d crossings %d\n",
              iso_spread, iso_cross, aniso_spread, aniso_cross);
  check(aniso_spread > iso_spread + 60,
        "#14 anisotropy keeps the horizontal detail isotropic loses");
  check(aniso_cross > 80, "#14 and the stripes are still stripes");
  // The vertical ramp has to come through both, or the squashed quad sampled
  // the wrong rows and the stripe result means nothing.
  check(channel(aniso, 256, 2, 1) < 60 && channel(aniso, 256, 29, 1) > 190 &&
            channel(iso, 256, 2, 1) < 60 && channel(iso, 256, 29, 1) > 190,
        "#14 both sampled the full height of the atlas");

  // Turning it back off returns the isotropic picture, which is what says the
  // difference above was the anisotropy and not a stale frame.
  set_texture_anisotropy(tex, 1);
  int off_spread = 0, off_cross = 0;
  stripe_detail(squashed(tex), 16, off_spread, off_cross);
  check(texture_anisotropy(tex) == 1 && off_spread == iso_spread,
        "#14 turning anisotropy off gives the old pixels back");

  // The interactions, on a live texture rather than on the policy function.
  set_texture_anisotropy(tex, 8);
  set_texture_filter(tex, TEXTURE_FILTER_TRILINEAR);
  check(texture_anisotropy(tex) == 8,
        "#14 set_texture_filter(trilinear) keeps the anisotropy");
  set_texture_wrap(tex, TEXTURE_WRAP_REPEAT);
  check(texture_anisotropy(tex) == 8,
        "#14 a wrap change doesn't take the anisotropy away");
  int wrapped_spread = 0, wrapped_cross = 0;
  stripe_detail(squashed(tex), 16, wrapped_spread, wrapped_cross);
  std::printf("  after a wrap change at 8x: spread %d crossings %d\n",
              wrapped_spread, wrapped_cross);
  check(wrapped_spread > iso_spread + 40,
        "#14 and the pixels agree, not just the remembered state");
  set_texture_wrap(tex, TEXTURE_WRAP_CLAMP);

  // A per-draw override carries the whole state. This is the sampler cache:
  // keyed on the filter alone, a trilinear override handed back a plain
  // clamped sampler and the anisotropy went with it.
  int override_spread = 0, override_cross = 0;
  stripe_detail(squashed(tex, TEXTURE_FILTER_TRILINEAR), 16, override_spread,
                override_cross);
  check(override_spread > iso_spread + 40,
        "#14 a per-draw filter override keeps the anisotropy");
  int point_override_spread = 0, point_override_cross = 0;
  stripe_detail(squashed(tex, TEXTURE_FILTER_POINT), 16, point_override_spread,
                point_override_cross);
  check(texture_anisotropy(tex) == 8,
        "#14 and an override doesn't change the texture's own state");

  set_texture_filter(tex, TEXTURE_FILTER_BILINEAR);
  check(texture_anisotropy(tex) == 1 &&
            texture_filter(tex) == TEXTURE_FILTER_BILINEAR,
        "#14 bilinear turns anisotropy off, and says so");
  set_texture_anisotropy(tex, 64);
  check(texture_anisotropy(tex) == 16 &&
            texture_filter(tex) == TEXTURE_FILTER_TRILINEAR,
        "#14 a request past the ceiling clamps and promotes");

  // Point really is nearest now. Sokol mapped it to a linear sampler, so
  // magnifying two texels blended across the boundary however hard you asked.
  const uint8_t two[8] = {0, 0, 0, 255, 255, 255, 255, 255};
  TextureType small = load_texture_from_rgba(two, 2, 1, TEXTURE_FILTER_POINT);
  check(texture_filter(small) == TEXTURE_FILTER_POINT, "#14 point is point");
  auto magnified = [&](TextureType t) {
    return render([&] {
      draw_texture_pro(t, RectangleType{0, 0, 2, 1}, RectangleType{0, 0, 200, 40},
                       Vector2Type{0, 0}, 0.f, Color{255, 255, 255, 255});
    });
  };
  auto point_px = magnified(small);
  int point_mid = 0;
  for (int x = 0; x < 200; x++) {
    const int v = channel(point_px, x, 20, 0);
    if (v > 16 && v < 239) point_mid++;
  }
  set_texture_filter(small, TEXTURE_FILTER_BILINEAR);
  auto linear_px = magnified(small);
  int linear_mid = 0;
  for (int x = 0; x < 200; x++) {
    const int v = channel(linear_px, x, 20, 0);
    if (v > 16 && v < 239) linear_mid++;
  }
  std::printf("  magnified 2 texels: point %d blended px, bilinear %d\n",
              point_mid, linear_mid);
  check(point_mid == 0, "#14 point sampling blends nothing");
  check(linear_mid > 20, "#14 bilinear blends across the boundary");
  unload_texture(small);

  // Head-on minification, which is hanabi's actual icon case and a claim
  // about mips rather than anisotropy: a 512 atlas drawn at 32px should come
  // back near the atlas's own average instead of aliasing to whichever texels
  // the sample points happened to land on.
  set_texture_anisotropy(tex, 1);
  auto tiny = render([&] {
    draw_texture_pro(tex, RectangleType{0, 0, kAtlas, kAtlas},
                     RectangleType{0, 0, 32, 32}, Vector2Type{0, 0}, 0.f,
                     Color{255, 255, 255, 255});
  });
  int lo = 255, hi = 0;
  for (int y = 4; y < 28; y++)
    for (int x = 4; x < 28; x++) {
      lo = std::min(lo, channel(tiny, x, y, 0));
      hi = std::max(hi, channel(tiny, x, y, 0));
    }
  std::printf("  512 atlas at 32px, trilinear: red %d..%d (average is 127)\n",
              lo, hi);
  check(lo > 90 && hi < 165,
        "#14 a minified atlas averages instead of aliasing");

  // OwnedTexture carries the same calls, and its default matches the loaders.
  {
    auto owned = OwnedTexture::from_rgba(atlas, kAtlas, kAtlas);
    check(owned.valid() && owned.filter() == TEXTURE_FILTER_TRILINEAR,
          "#14 OwnedTexture defaults to trilinear too");
    owned.set_anisotropy(4);
    check(owned.anisotropy() == 4, "#14 OwnedTexture::set_anisotropy works");
  }

  unload_texture(tex);
#ifdef AFTER_HOURS_USE_RAYLIB
  g::shutdown();
#endif
  std::printf("texture_sampling_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
