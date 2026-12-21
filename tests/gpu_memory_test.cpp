// graphics::gpu_bytes_in_use (hanabi #126), by exact delta.
//
// A ledger that is merely plausible is the w*h*4 guess this replaces, so every
// check here is an arithmetic answer: a mip chain, sokol's renaming slots, an
// MSAA target's samples and resolve image, a font atlas doubling.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/low_level_draw.h>

#include <cstdio>
#include <string>
#include <vector>

namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static void check_delta(std::size_t before, std::size_t expected,
                        const std::string &what) {
  const std::size_t now = g::gpu_bytes_in_use();
  if (now != before + expected)
    std::printf("  %s: %zu -> %zu, wanted +%zu\n", what.c_str(), before, now,
                expected);
  check(now == before + expected, what);
}

int main() {
  check(g::gpu_bytes_in_use() == 0 && g::gpu_image_count() == 0,
        "nothing before init");
  g::Config config;
  config.display = g::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  config.title = "gpu memory";
  if (!g::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  // The headless target alone: colour and depth, four bytes a pixel each.
  std::printf("after init: %zu bytes, %zu images\n", g::gpu_bytes_in_use(),
              g::gpu_image_count());
  check(g::gpu_bytes_in_use() == 64 * 64 * 4 * 2,
        "init is the headless render target and nothing else counted");
  check(g::gpu_image_count() == 2, "which is two attachments");

  std::size_t before = g::gpu_bytes_in_use();
  afterhours::Font font = afterhours::load_font_from_file(
      AFTERHOURS_TEST_FIXTURES "/AtkinsonHyperlegible-Regular.ttf");
#ifdef AFTER_HOURS_SOKOL
  check(font.id != FONS_INVALID, "font loads");
  // R8, dynamic, so two renaming slots: twice the atlas a caller would guess.
  check_delta(before, 2048 * 2048 * 2, "the font atlas, both slots");
  check(g::gpu_image_count() == 3, "counted as one image");

  auto *ctx = g::metal_detail::g_fons_ctx;
  before = g::gpu_bytes_in_use();
  check(afterhours::expand_font_atlas(ctx), "atlas expands");
  check_delta(before,
              (std::size_t{4096} * 4096 - std::size_t{2048} * 2048) * 2,
              "and the ledger grows with it rather than adding a second atlas");
  check(afterhours::shrink_font_atlas(), "atlas shrinks");
  check(g::gpu_bytes_in_use() == before, "and shrinks back");
#else
  check(font.texture.id != 0, "font loads");
  check(g::gpu_bytes_in_use() > before, "the font atlas is counted");
  check(g::gpu_image_count() == 3, "as one image");
  const std::size_t with_font = g::gpu_bytes_in_use();
  afterhours::unload_font(font);
  check(g::gpu_bytes_in_use() == before && with_font > before,
        "unloading the font gives its atlas back");
#endif

  std::vector<std::uint8_t> pixels(64 * 32 * 4, 200);
  before = g::gpu_bytes_in_use();
  const std::size_t images = g::gpu_image_count();
  TextureType texture =
      afterhours::load_texture_from_rgba(pixels.data(), 64, 32);
#ifdef AFTER_HOURS_SOKOL
  // Base plus six mips, times the two textures a dynamic image really is.
  check_delta(before, (2048 + 512 + 128 + 32 + 8 + 2 + 1) * 4 * 2,
              "a texture is its mip chain times its renaming slots");
#else
  check_delta(before, 64 * 32 * 4, "a raylib texture with no mips yet");
  afterhours::gen_texture_mipmaps(texture);
  std::size_t chain = 0;
  for (int mip = 0; mip < texture.mipmaps; ++mip)
    chain += static_cast<std::size_t>(std::max(64 >> mip, 1)) *
             std::max(32 >> mip, 1) * 4;
  check(texture.mipmaps > 1, "mipmaps were generated");
  check_delta(before, chain, "and the chain replaces the entry, not adds one");
#endif
  check(g::gpu_image_count() == images + 1, "one more image");
  afterhours::unload_texture(texture);
  check(g::gpu_bytes_in_use() == before && g::gpu_image_count() == images,
        "unload gives it all back");

  before = g::gpu_bytes_in_use();
  auto target = afterhours::load_render_texture(32, 16);
  check_delta(before, 32 * 16 * 4 * 2, "a render target is colour and depth");
  afterhours::unload_render_texture(target);
  check(g::gpu_bytes_in_use() == before, "both attachments go");

#ifdef AFTER_HOURS_SOKOL
  auto msaa = afterhours::load_msaa_render_texture(16, 16, 4);
  if (msaa.color_img_id != 0) {
    check_delta(before, 16 * 16 * 4 * 4 * 2 + 16 * 16 * 4,
                "MSAA is its samples plus the resolve image");
    check(g::gpu_image_count() == images + 3, "three images");
    afterhours::unload_render_texture(msaa);
    check(g::gpu_bytes_in_use() == before, "and all of it goes");
  }
#endif

  const std::vector<std::uint8_t> vertices(1000, 7);
  before = g::gpu_bytes_in_use();
  afterhours::VertexBuffer buffer =
      afterhours::load_vertex_buffer(vertices, true);
  check(buffer.id != 0, "vertex buffer loads");
#ifdef AFTER_HOURS_SOKOL
  check_delta(before, 2000, "a dynamic buffer is its renaming slots too");
#else
  check_delta(before, 1000, "a vertex buffer is its bytes");
#endif
  check(g::gpu_memory().buffer_count == 1 &&
            g::gpu_memory().buffer_bytes == g::gpu_bytes_in_use() - before,
        "buffers are attributed apart from images");
  afterhours::unload_vertex_buffer(buffer);
  check(g::gpu_bytes_in_use() == before, "and freed apart from them");

  // The instrument's actual job: churn is flat, a leak is not.
  before = g::gpu_bytes_in_use();
  for (int i = 0; i < 200; ++i) {
    TextureType each = afterhours::load_texture_from_rgba(pixels.data(), 64, 32);
    afterhours::unload_texture(each);
  }
  check(g::gpu_bytes_in_use() == before, "200 create/destroy pairs are flat");
  std::vector<TextureType> held;
  for (int i = 0; i < 10; ++i)
    held.push_back(afterhours::load_texture_from_rgba(pixels.data(), 64, 32));
  const std::size_t one = (g::gpu_bytes_in_use() - before) / 10;
  check(one > 0 && g::gpu_bytes_in_use() == before + one * 10,
        "ten held textures are ten textures");
  for (auto &each : held)
    afterhours::unload_texture(each);
  check(g::gpu_bytes_in_use() == before, "and letting go is exact");

  g::shutdown();
  check(g::gpu_bytes_in_use() == 0 && g::gpu_image_count() == 0,
        "shutdown clears the ledger with the context");
  std::printf("gpu_memory_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
