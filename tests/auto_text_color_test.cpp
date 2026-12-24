// Auto-text fallback parity across rendering backends: the monochrome and
// bi-chromatic auto_text_color resolutions must return the same RGB no
// matter which backend this TU was built with, so a screen looks identical
// on raylib and sokol. Registered in both ALL_TESTS and RAYLIB_TESTS.

#include <cmath>
#include <cstdio>

#include "../src/plugins/color.h"

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static bool eq(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static void check(Color got, Color want, const char *what) {
  checks++;
  if (!eq(got, want)) {
    failures++;
    std::printf("  FAIL: %s (got %d,%d,%d, want %d,%d,%d)\n", what,
                got.r, got.g, got.b, want.r, want.g, want.b);
  }
}

int main() {
  const Color raywhite{245, 245, 245, 255};
  const Color white{255, 255, 255, 255};
  const Color black{0, 0, 0, 255};

  check(colors::UI_WHITE, raywhite, "UI_WHITE keeps #F5F5F5 for fills/tints");
  check(colors::UI_BLACK, black, "UI_BLACK is black");
  check(colors::AUTO_TEXT_WHITE, white, "auto-text white is pure white");
  check(colors::AUTO_TEXT_BLACK, black, "auto-text black is pure black");

  // Dark backgrounds (luminance <= 0.179) resolve to the white fallback.
  for (const Color bg : {Color{0, 0, 0, 255}, Color{80, 80, 80, 255},
                         Color{115, 115, 115, 255}, Color{12, 27, 51, 255},
                         Color{110, 110, 110, 255}}) {
    check(colors::auto_text_color(bg), white, "auto text on dark bg");
  }

  // Light backgrounds resolve to black.
  for (const Color bg : {Color{255, 255, 255, 255}, Color{130, 130, 130, 255},
                         Color{150, 150, 150, 255}}) {
    check(colors::auto_text_color(bg), black, "auto text on light bg");
  }

  // The case that filed this: #F5F5F5 on #737373 is 4.35:1, under the
  // 4.5:1 the fallback exists to reach. Pure white is 4.74:1.
  const Color gray{115, 115, 115, 255};
  const float ratio = colors::contrast_ratio(colors::auto_text_color(gray), gray);
  checks++;
  if (std::fabs(ratio - 4.74f) > 0.02f) {
    failures++;
    std::printf("  FAIL: auto text on #737373 (got %.3f, want 4.74)\n", ratio);
  }

  // No background gets a fallback under 4.5:1, which #F5F5F5 could not say.
  float worst = 21.f;
  for (int r = 0; r <= 255; r += 17)
    for (int g = 0; g <= 255; g += 17)
      for (int b = 0; b <= 255; b += 17) {
        const Color bg{static_cast<unsigned char>(r),
                       static_cast<unsigned char>(g),
                       static_cast<unsigned char>(b), 255};
        worst = std::fmin(worst,
                          colors::contrast_ratio(colors::auto_text_color(bg), bg));
      }
  checks++;
  if (worst < 4.5f) {
    failures++;
    std::printf("  FAIL: worst auto-text contrast %.3f under 4.5\n", worst);
  }

  // Bi-chromatic overload falls back to the same white when neither option
  // meets the minimum contrast, on a bg where the white fallback wins.
  check(colors::auto_text_color(Color{80, 80, 80, 255},
                                Color{60, 60, 60, 255}, Color{70, 70, 70, 255}),
        white, "bi-chromatic fallback is pure white");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures != 0;
}
