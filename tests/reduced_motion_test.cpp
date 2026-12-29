#include <afterhours/src/plugins/reduced_motion.h>
#include <afterhours/src/plugins/ui/theme.h>

#include <cstdio>
#include <string>

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

int main() {
  printf("Running reduced motion tests...\n\n");

  const bool first = afterhours::os::reduced_motion_enabled();
  const bool second = afterhours::os::reduced_motion_enabled();
  check(first == second, "the OS query is stable across calls");
#if defined(__APPLE__)
  check(afterhours::os::reduced_motion_known().has_value() &&
            afterhours::os::reduce_transparency_known().has_value() &&
            afterhours::os::increase_contrast_known().has_value(),
        "macOS answers all three display questions");
#endif
  check(afterhours::os::detail::parse_setting_bool("true\n") == true &&
            afterhours::os::detail::parse_setting_bool("'false'") == false &&
            !afterhours::os::detail::parse_setting_bool("maybe").has_value(),
        "gsettings answers parse, and junk is unknown not false");
  {
    bool was = true;
    afterhours::os::Accessibility cache{true, true, true};
    check(!afterhours::os::refresh_accessibility_on_focus(true, was, cache),
          "still focused is not a re-read");
    afterhours::os::refresh_accessibility_on_focus(false, was, cache);
    const bool changed =
        afterhours::os::refresh_accessibility_on_focus(true, was, cache);
    check(cache == afterhours::os::accessibility() &&
              changed == (cache != afterhours::os::Accessibility{true, true, true}),
          "focus gain re-reads the OS settings");
  }
  {
    afterhours::ui::Theme t;
    t.selection.a = 80;
    t.font_muted = t.surface; // invisible muted text
    t.apply_accessibility(true, true);
    check(t.selection.a == 255 && t.reduce_transparency && t.high_contrast,
          "reduce transparency makes theme colours opaque");
    check(afterhours::colors::contrast_ratio(t.font, t.surface) >= 6.5f &&
              afterhours::colors::contrast_ratio(t.font_muted, t.surface) >= 4.4f,
          "high contrast is measured, not a flag");
    check(afterhours::colors::contrast_ratio(t.subtle_border(), t.surface) >= 2.9f,
          "subtle borders stop being subtle under high contrast");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
