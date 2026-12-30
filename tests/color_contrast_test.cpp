// The public contrast helper a custom widget calls: colors::contrast_ratio
// from color.h alone, no UI headers. Pins the WCAG values so the function
// cannot quietly change formula or sink back behind an internal header.

#include <cmath>
#include <cstdio>

#include "../src/plugins/color.h"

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

static void check_approx(float got, float want, const char *what) {
  checks++;
  if (std::fabs(got - want) > 0.01f) {
    failures++;
    std::printf("  FAIL: %s (got %.3f, want %.3f)\n", what, got, want);
  }
}

int main() {
  const Color black{0, 0, 0, 255};
  const Color white{255, 255, 255, 255};
  const Color aa_gray{0x76, 0x76, 0x76, 255};

  check_approx(colors::contrast_ratio(black, white), 21.f,
               "black on white is 21:1");
  check_approx(colors::contrast_ratio(white, black), 21.f,
               "ratio is symmetric");
  check_approx(colors::contrast_ratio(aa_gray, aa_gray), 1.f,
               "a colour against itself is 1:1");
  check_approx(colors::contrast_ratio(aa_gray, white), 4.54f,
               "#767676 on white is 4.54:1 (the AA boundary grey)");
  check(colors::wcag_compliance(black, white) == colors::WCAGLevel::AAA,
        "black on white reaches AAA");
  check_approx(colors::luminance(white), 1.f, "white luminance is 1");
  check_approx(colors::luminance(black), 0.f, "black luminance is 0");

  // Mid grey is the trap: white on #808080 only reaches about 3.95:1, while
  // black reaches about 5.32:1, so ensure_contrast has to go dark here even
  // though the background luminance is well under a half.
  const Color mid_gray{128, 128, 128, 255};
  check(colors::contrast_ratio(colors::ensure_contrast(mid_gray, mid_gray),
                               mid_gray) >= 4.5f,
        "ensure_contrast reaches AA on mid grey");
  check(colors::contrast_ratio(colors::ensure_contrast(white, mid_gray),
                               mid_gray) >= 4.5f,
        "ensure_contrast crosses mid grey when only dark works");
  check(colors::contrast_ratio(
            colors::ensure_contrast(black, Color{30, 30, 30, 255}),
            Color{30, 30, 30, 255}) >= 4.5f,
        "ensure_contrast still lightens on a dark background");
  // A 3:1 border target (control_border's) is reachable toward white on
  // the same grey, so the direction callers tuned around doesn't flip.
  const Color border = colors::ensure_contrast(mid_gray, mid_gray, 3.f);
  check(colors::contrast_ratio(border, mid_gray) >= 3.f && border.r > 128,
        "ensure_contrast keeps lightening when lightening reaches 3:1");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures != 0;
}
