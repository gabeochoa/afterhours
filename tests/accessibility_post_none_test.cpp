// None backend: transform_color still checks a palette, and the frame
// pass refuses instead of pretending. graphics.h doesn't exist here, so
// this also keeps the header's real-backend includes honest.
#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/accessibility_post.h>

#include <cstdio>

using namespace afterhours;
namespace acc = afterhours::accessibility;

int main() {
  int failures = 0;
  const auto check = [&](bool ok, const char *what) {
    if (!ok) {
      std::fprintf(stderr, "  FAIL: %s\n", what);
      failures++;
    }
  };
  const Color red = acc::transform_color(
      Color{220, 40, 40, 255}, {acc::Vision::Deuteranopia, 1.f});
  check(red.r == 143 && red.g == 128 && red.b == 30,
        "palette maths matches the published matrix");
  acc::PostProcess post;
  graphics::RenderTextureType frame{};
  check(post.apply(frame), "off is still free");
  post.settings = acc::Settings::high_contrast();
  check(!post.apply(frame), "an enabled pass refuses");
  check(!post.has_resources(), "a refused pass allocates nothing");
  std::printf("accessibility_post_none_test: %d/4 checks passed\n",
              4 - failures);
  return failures ? 1 : 0;
}
