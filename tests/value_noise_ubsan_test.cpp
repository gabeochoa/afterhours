// gen_image_value_noise hashed in signed arithmetic: x * 374761393 passes
// INT_MAX at x = 6, so every ordinary image was undefined behaviour and a
// sanitized consumer aborted in a noise function. The Makefile builds this
// one test with UBSan and recovery off, so reaching the checks at all is
// half the assertion.
//
// The other half is that nobody's art changed. The hashes below were taken
// from the signed version on main (where the hardware wrapped), over a
// plain image, a negative offset at a fractional scale, and lattice
// coordinates far from the origin.

#define AFTER_HOURS_USE_NONE
#include <afterhours/src/image.h>

#include <cstdint>
#include <cstdio>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static std::uint64_t fnv(const Image &image) {
  std::uint64_t h = 14695981039346656037ULL;
  for (const std::uint8_t b : image.rgba) {
    h ^= b;
    h *= 1099511628211ULL;
  }
  return h;
}

int main() {
  struct Case {
    int width, height, offset_x, offset_y;
    float scale;
    std::uint64_t bytes;
    const char *what;
  };
  const Case cases[] = {
      {64, 48, 0, 0, 1.f, 0xefb7073065ed1650ULL, "ordinary image"},
      {37, 23, -13, 7, 2.5f, 0x697a8be7522b631bULL,
       "negative offset, fractional scale"},
      {16, 16, 1000, -999, 1.f, 0x0629749f3c4139e7ULL,
       "lattice far from the origin, both signs"},
  };
  for (const Case &c : cases) {
    const auto image =
        gen_image_value_noise(c.width, c.height, c.offset_x, c.offset_y,
                              c.scale);
    check(image.has_value(), c.what);
    if (!image)
      continue;
    check(fnv(*image) == c.bytes, c.what);
    check(image->rgba.size() ==
              static_cast<std::size_t>(c.width * c.height * 4),
          "the image is the size that was asked for");
    bool grey_and_opaque = true;
    for (std::size_t i = 0; i < image->rgba.size(); i += 4)
      grey_and_opaque &= image->rgba[i] == image->rgba[i + 1] &&
                         image->rgba[i] == image->rgba[i + 2] &&
                         image->rgba[i + 3] == 255;
    check(grey_and_opaque, "every pixel is still opaque grey");
  }

  // A lattice the signed hash could not reach at all without overflowing
  // several times over, at a size a game would actually ask for.
  const auto big = gen_image_value_noise(512, 512, -4096, 4096, 4.f);
  check(big.has_value() && fnv(*big) != 0,
        "a 512x512 image far from the origin generates");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
