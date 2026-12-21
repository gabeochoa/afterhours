// label_inset_test.cpp
// The 5px label inset used to be an unnamed literal, so apps hardcoded their
// own copy and the two drifted. Contract: the inset is readable, and padding
// that does nothing says so.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/rendering.h>

#include <cstdio>
#include <string>
#include <string_view>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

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


// Measured, not taken on trust: wm has 541 elements setting it, so the answer
// decides whether warning about them is right.
static void padding_probe() {
  float sizes[2] = {0.f, 0.f};
  int i = 0;
  for (float pad : {12.f, 40.f}) {
    ui_test::ImmTestHarness h;
    button(h.context(), mk(h.root(), 0),
                ComponentConfig{}
                    .with_label("hello")
                    .with_padding(Padding{.top = pixels(pad),
                                          .left = pixels(pad),
                                          .bottom = pixels(pad),
                                          .right = pixels(pad)})
                    .with_debug_name("pad_probe"));
    h.layout_only();
    UIComponent *c = h.find("pad_probe");
    sizes[i++] = c ? c->rect().width : -1.f;
  }
  printf("  label-only width at pad 12 = %.1f, at pad 40 = %.1f\n", sizes[0],
         sizes[1]);
  // Identical: accepted, stored, ignored. If padding ever starts working the
  // warning has to go with it.
  check(sizes[0] == sizes[1],
        "padding on a label-only element does nothing, hence the warning");
}

static void default_padding_does_not_warn() {
  ui_test::ImmTestHarness h;
  static std::string warnings;
  const auto previous_sink = log_sink_fn;
  log_sink_fn = [](const char *level, const char *message) {
    if (std::string_view(level).find("WARN") != std::string_view::npos)
      warnings += message;
  };
  auto render_button = [&](ComponentConfig config) {
    auto result =
        button(h.context(), mk(h.root(), 0),
               config.with_label("hello").with_debug_name("padding_warning_probe"));
    h.layout_only();
    warn_ignored_label_padding(result.ent(), result.ent().get<UIComponent>());
  };
  render_button(ComponentConfig{});
  check(warnings.find("padding_warning_probe") == std::string::npos,
        "an unpadded button does not produce a user styling warning");
  check(h.find("padding_warning_probe")->computed_padd[Axis::X] == 0.f,
        "a button carries no padding nobody asked for");
  // The migration spelling for an auto-sized button: padding is what gives
  // it room, so it must not be warned about as doing nothing.
  render_button(ComponentConfig{}
                    .with_size(ComponentSize{children(), children()})
                    .with_padding(Spacing::sm));
  check(warnings.find("padding_warning_probe") == std::string::npos,
        "padding on a children()-sized label does something, and says nothing");
  check(h.find("padding_warning_probe")->computed_padd[Axis::X] > 0.f,
        "and it is really there");
  render_button(ComponentConfig{}.with_padding(Spacing::sm));
  check(warnings.find("padding_warning_probe") != std::string::npos,
        "explicit padding on a fixed leaf label still warns");
  log_sink_fn = previous_sink;
}

int main() {
  printf("=== label inset ===\n\n");

  default_padding_does_not_warn();
  padding_probe();

  check(kTextInset == 5.f, "the inset is exposed, not buried in rendering.h");

  {
    const RectangleType box{0.f, 0.f, 200.f, 40.f};
    const Vector2Type inset = text_inset_for(box);
    printf("  200x40 -> inset %.1f,%.1f\n", inset.x, inset.y);
    check(inset.x == kTextInset && inset.y == kTextInset,
          "a roomy box gets the whole inset");
  }

  // Too small to spend 5px, so a caller has to ask rather than assume.
  {
    const RectangleType tight{0.f, 0.f, 8.f, 6.f};
    const Vector2Type inset = text_inset_for(tight);
    printf("  8x6 -> inset %.1f,%.1f\n", inset.x, inset.y);
    check(inset.x < kTextInset && inset.y < kTextInset,
          "a tight box gets less, so the constant alone is not the answer");
    check(inset.x <= tight.width * 0.4f + 0.01f,
          "and never more than 40% of the box");
  }

  {
    const Vector2Type inset = text_inset_for(RectangleType{0.f, 0.f, 0.f, 0.f});
    check(inset.x == 0.f && inset.y == 0.f, "a zero box insets by nothing");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
