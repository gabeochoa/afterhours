// load_texture's max_dimension (hanabi #125): the area filter itself, then
// the same file through whichever backend this binary was built against.
// One source, four binaries -- none, PSX, raylib and sokol -- because a cap
// that only one backend honours is an API a consumer cannot call.

#define FMT_HEADER_ONLY
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) && \
    !defined(AFTER_HOURS_USE_METAL) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_PSX)
#define AFTER_HOURS_USE_NONE
#endif
#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include <fmt/format.h>
#include <afterhours/ah.h>
#else
#include <afterhours/src/graphics.h>
#endif
#include <afterhours/src/image.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static std::vector<std::uint8_t> pixels(int w, int h, Color colour) {
  std::vector<std::uint8_t> out(static_cast<std::size_t>(w) * h * 4);
  for (std::size_t i = 0; i < out.size(); i += 4) {
    out[i] = colour.r;
    out[i + 1] = colour.g;
    out[i + 2] = colour.b;
    out[i + 3] = colour.a;
  }
  return out;
}

static void set(std::vector<std::uint8_t> &rgba, int w, int x, int y,
                Color c) {
  std::uint8_t *p = rgba.data() + (static_cast<std::size_t>(y) * w + x) * 4;
  p[0] = c.r;
  p[1] = c.g;
  p[2] = c.b;
  p[3] = c.a;
}

static void check_resample() {
  using image_resample::fit;
  check(fit(3024, 1964, 420).width == 420 && fit(3024, 1964, 420).height == 273,
        "a Retina grab fits the 420 box it is drawn in");
  check(fit(3024, 1964, 64).width == 64 && fit(3024, 1964, 64).height == 42,
        "and the 64px chip");
  check(fit(1964, 3024, 420).width == 273 && fit(1964, 3024, 420).height == 420,
        "the long side is the one capped, whichever it is");
  check(fit(32, 32, 420).width == 32, "a cap is not an upscale");
  check(fit(320, 200, 0).width == 320 && fit(320, 200, -1).width == 320,
        "zero or less means no cap");
  check(fit(1, 1000, 10).width == 1 && fit(1, 1000, 10).height == 10,
        "a sliver keeps its one pixel");
  check(fit(0, 10, 10).width == 0, "no image, no size");

  // One-pixel checkerboard: the case point sampling gets wholly wrong. Every
  // output pixel covers as much black as white, so every one is mid grey.
  auto checker = pixels(64, 64, Color{0, 0, 0, 255});
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 64; ++x)
      if ((x + y) % 2)
        set(checker, 64, x, y, Color{255, 255, 255, 255});
  const auto small = image_resample::downscale_rgba(checker.data(), 64, 64, {8, 8});
  bool grey = small.size() == 8 * 8 * 4;
  for (std::size_t i = 0; grey && i < small.size(); i += 4)
    grey = small[i] == 128 && small[i + 1] == 128 && small[i + 2] == 128 &&
           small[i + 3] == 255;
  check(grey, "a checkerboard averages to grey instead of aliasing");

  // A ratio that does not divide: the middle pixel is split between both
  // outputs, half each, rather than rounded into one of them.
  auto row = pixels(3, 1, Color{0, 0, 0, 255});
  set(row, 3, 1, 0, Color{255, 255, 255, 255});
  const auto two = image_resample::downscale_rgba(row.data(), 3, 1, {2, 1});
  check(two.size() == 8 && two[0] == 85 && two[4] == 85,
        "fractional edge pixels count for the part they cover");

  // Transparent white must not lighten the opaque black beside it.
  auto edge = pixels(2, 1, Color{0, 0, 0, 255});
  set(edge, 2, 1, 0, Color{255, 255, 255, 0});
  const auto one = image_resample::downscale_rgba(edge.data(), 2, 1, {1, 1});
  check(one.size() == 4 && one[0] == 0 && one[1] == 0 && one[2] == 0 &&
            one[3] == 128,
        "invisible RGB does not bleed into a sprite edge");

  auto invisible = pixels(4, 4, Color{255, 0, 0, 0});
  const auto gone =
      image_resample::downscale_rgba(invisible.data(), 4, 4, {1, 1});
  check(gone.size() == 4 && gone[0] == 0 && gone[3] == 0,
        "a transparent box has no colour to recover");

  // Every source pixel contributes, including one no sample point lands on.
  auto dot = pixels(10, 10, Color{0, 0, 0, 255});
  set(dot, 10, 7, 3, Color{255, 255, 255, 255});
  const auto mean = image_resample::downscale_rgba(dot.data(), 10, 10, {1, 1});
  check(mean.size() == 4 && mean[0] == 3,
        "one bright pixel in a hundred still counts");

  check(image_resample::downscale_rgba(checker.data(), 64, 64, {64, 64}) ==
            checker,
        "the same size is the same bytes");
  check(image_resample::downscale_rgba(checker.data(), 64, 64, {128, 64})
            .empty(),
        "an upscale is refused rather than invented");
  check(image_resample::downscale_rgba(nullptr, 64, 64, {8, 8}).empty(),
        "no pixels, no result");
}

static std::filesystem::path write_fixture() {
#if defined(AFTER_HOURS_USE_RAYLIB)
  const char *name = "afterhours_load_texture_max_raylib.png";
#elif defined(AFTER_HOURS_SOKOL)
  const char *name = "afterhours_load_texture_max_sokol.png";
#elif defined(AFTER_HOURS_USE_PSX)
  const char *name = "afterhours_load_texture_max_psx.png";
#else
  const char *name = "afterhours_load_texture_max_none.png";
#endif
  Image image{320, 200, pixels(320, 200, Color{0, 0, 0, 255})};
  for (int y = 0; y < 200; ++y)
    for (int x = 0; x < 320; ++x)
      if ((x + y) % 2)
        set(image.rgba, 320, x, y, Color{255, 255, 255, 255});
  const auto png = encode_image(image);
  check(png.has_value(), "fixture encodes");
  const std::filesystem::path path = std::filesystem::temp_directory_path() / name;
  std::ofstream out(path, std::ios::binary);
  if (png)
    out.write(reinterpret_cast<const char *>(png->data()),
              static_cast<std::streamsize>(png->size()));
  return path;
}

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
static void check_live(const std::filesystem::path &path) {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  config.title = "load texture max";
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return;
  }
  TextureType full = load_texture(path.string().c_str());
  check(full.width == 320 && full.height == 200, "no cap loads the file's size");
  unload_texture(full);

  TextureType roomy = load_texture(path.string().c_str(), 1024);
  check(roomy.width == 320 && roomy.height == 200,
        "a cap the file already fits changes nothing");
  unload_texture(roomy);

  TextureType chip = load_texture(path.string().c_str(), 80);
  check(chip.width == 80 && chip.height == 50,
        "the resident texture is the capped size");
  const auto back = read_texture_rgba(chip);
  check(back.has_value() && back->width == 80 && back->height == 50,
        "the capped texture reads back at that size");
  if (back && back->pixels.size() == 80 * 50 * 4) {
    bool grey = true;
    for (std::size_t i = 0; i < back->pixels.size(); i += 4)
      grey = grey && std::abs(static_cast<int>(back->pixels[i]) - 128) <= 2 &&
             back->pixels[i + 3] == 255;
    check(grey, "what reached the GPU is the averaged checkerboard");
  }
  unload_texture(chip);

  OwnedTexture owned = OwnedTexture::load(path.string().c_str(), 40);
  check(owned.valid() && owned.width() == 40 && owned.height() == 25,
        "OwnedTexture forwards the cap");
  owned.reset();

  TextureType missing = load_texture("/nonexistent/afterhours.png", 64);
  check(missing.width == 0, "a capped missing file is still missing");
  graphics::shutdown();
}
#endif

int main() {
  check_resample();
  const std::filesystem::path path = write_fixture();
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  check_live(path);
#elif defined(AFTER_HOURS_USE_PSX)
  psx::budget::configure({.console = psx::Console::PS2});
  const std::size_t before = psx::budget::report().vram_used_bytes;
  TextureType chip = load_texture(path.string().c_str(), 80);
  check(chip.width == 80.f && chip.height == 50.f, "PSX charges the capped size");
  const std::size_t capped = psx::budget::report().vram_used_bytes - before;
  TextureType full = load_texture(path.string().c_str());
  const std::size_t natural =
      psx::budget::report().vram_used_bytes - before - capped;
  check(capped > 0 && natural > capped,
        "the budget sees the saving, not just the handle");
  unload_texture(chip);
  unload_texture(full);
#else
  TextureType none = load_texture(path.string().c_str(), 80);
  check(none.width == 0, "the none backend holds no pixels to shrink");
#endif
  std::error_code ignored;
  std::filesystem::remove(path, ignored);
  std::printf("load_texture_max_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}
