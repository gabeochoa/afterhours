// pseudo_locale_alloc_test.cpp
// Pseudo-localization off must cost a label nothing. Hanabi's allocation
// gate went red because apply_label built pseudo_localize(text, None)
// twice per label (and twice per tooltip, plus a copy of the spans), and
// None returned a fresh std::string -- so every label past the
// small-string buffer paid heap allocations every frame for a transform
// that changes nothing.
//
// The method here mirrors that measurement at library scale: build the
// same label for 100 frames, count operator new on frames 2..100 only
// (frame 1 creates the components and grows their capacity, so it is the
// warm-up), and compare a label past the small-string buffer against the
// same shape with short text. The assertion is the delta -- long text
// costs no more than short -- rather than an absolute number, because an
// absolute count would be a claim about the standard library's growth
// policy, not about this code.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/pseudo_locale.h>
#include <afterhours/src/plugins/ui/styling_defaults.h>

#include <cstdlib>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static std::size_t g_allocs = 0;
static bool g_counting = false;
void *operator new(std::size_t n) {
  if (g_counting)
    g_allocs++;
  return std::malloc(n);
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

namespace {

struct PseudoGuard {
  explicit PseudoGuard(PseudoLocale mode) {
    UIStylingDefaults::get().set_pseudo_locale(mode);
  }
  ~PseudoGuard() {
    UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::None);
  }
};

constexpr int kFrames = 100;

// Operator-new calls apply_label makes on frames 2..100 for one config.
// The config is built by the caller, outside the window, so the only code
// counted is the label application itself -- no widget construction, no
// layout, nothing whose allocations could wander between runs.
std::size_t steady_allocs(const ComponentConfig &config) {
  ui_test::ImmTestHarness h;
  Entity &ent = h.coll.createEntity();
  imm::detail::apply_label(h.context(), ent, config); // frame 1: components + capacity
  g_allocs = 0;
  g_counting = true;
  for (int frame = 2; frame <= kFrames; ++frame)
    imm::detail::apply_label(h.context(), ent, config);
  g_counting = false;
  return g_allocs;
}

TextSpan span(const std::string &text, Color color) {
  TextSpan out;
  out.text = text;
  out.color = color;
  return out;
}

ComponentConfig label_only(const std::string &label) {
  ComponentConfig config;
  config.with_label(label);
  return config;
}

} // namespace

TEST(none_long_label_costs_no_more_than_short) {
  PseudoGuard guard(PseudoLocale::None);
  const std::string long_label = "a label that is forty characters long...";
  const std::string short_label = "ten chars.";
  CHECK(long_label.size() == 40);
  CHECK(short_label.size() == 10);

  const auto short_allocs = steady_allocs(label_only(short_label));
  const auto long_allocs = steady_allocs(label_only(long_label));
  std::printf("  label frames 2..100: 10-char %zu, 40-char %zu\n",
              short_allocs, long_allocs);
  CHECK(long_allocs <= short_allocs);
}

TEST(none_long_tooltip_costs_no_more_than_short) {
  PseudoGuard guard(PseudoLocale::None);
  const auto with_tooltip = [](const std::string &tip) {
    ComponentConfig config;
    config.with_label("ten chars.").with_tooltip(tip);
    return config;
  };
  const std::string long_tip = "a tooltip that is forty characters long.";
  CHECK(long_tip.size() == 40);

  const auto short_allocs = steady_allocs(with_tooltip("tooltip ok"));
  const auto long_allocs = steady_allocs(with_tooltip(long_tip));
  std::printf("  tooltip frames 2..100: 10-char %zu, 40-char %zu\n",
              short_allocs, long_allocs);
  CHECK(long_allocs <= short_allocs);
}

TEST(none_long_spans_cost_no_more_than_short) {
  PseudoGuard guard(PseudoLocale::None);
  // The plain label stays the same short string in both arms, so the only
  // thing that changes is the runs.
  const auto with_spans = [](std::vector<TextSpan> spans) {
    ComponentConfig config;
    config.with_label("ten chars.");
    config.styled_label = std::move(spans);
    return config;
  };
  const Color red{255, 0, 0, 255};
  const Color green{0, 255, 0, 255};

  const auto short_allocs = steady_allocs(
      with_spans({span("Save ", red), span("changes", green)}));
  const auto long_allocs = steady_allocs(with_spans(
      {span("a styled run that is well past the small string buffer", red),
       span("another styled run also past the small buffer limit", green)}));
  std::printf("  spans frames 2..100: short %zu, long %zu\n", short_allocs,
              long_allocs);
  CHECK(long_allocs <= short_allocs);
}

TEST(none_keeps_the_exact_text) {
  PseudoGuard guard(PseudoLocale::None);
  ui_test::ImmTestHarness h;
  Entity &ent = h.coll.createEntity();
  ComponentConfig config;
  config.with_label("a label that is forty characters long...")
      .with_tooltip("a tooltip that is forty characters long.");
  config.styled_label = {span(
      "a styled run that is well past the small string buffer",
      Color{255, 0, 0, 255})};
  imm::detail::apply_label(h.context(), ent, config);
  imm::detail::apply_label(h.context(), ent, config);

  CHECK(ent.get<HasLabel>().label == config.label);
  CHECK(ent.get<HasLabel>().spans == config.styled_label);
  CHECK(ent.get<HasTooltip>().text == config.tooltip_text);
}

TEST(double_words_still_doubles_label_tooltip_and_spans) {
  PseudoGuard guard(PseudoLocale::DoubleWords);
  ui_test::ImmTestHarness h;
  Entity &ent = h.coll.createEntity();
  ComponentConfig config;
  config.with_label("Save changes").with_tooltip("Keep your work");
  config.styled_label = {span("Save ", Color{255, 0, 0, 255}),
                         span("changes", Color{0, 255, 0, 255})};
  imm::detail::apply_label(h.context(), ent, config);
  imm::detail::apply_label(h.context(), ent, config);

  CHECK(ent.get<HasLabel>().label == "Save changes Save changes");
  CHECK(ent.get<HasTooltip>().text == "Keep your work Keep your work");
  CHECK(ent.get<HasLabel>().spans.size() == 4);
  if (ent.get<HasLabel>().spans.size() == 4)
    CHECK(ent.get<HasLabel>().spans[2].text == " Save ");
  // The config keeps the original, so flipping the mode off restores it.
  CHECK(config.label == "Save changes");
}

TEST(rtl_words_still_reverses) {
  PseudoGuard guard(PseudoLocale::RtlWords);
  ui_test::ImmTestHarness h;
  Entity &ent = h.coll.createEntity();
  ComponentConfig config;
  config.with_label("the quick fox").with_tooltip("one two three");
  imm::detail::apply_label(h.context(), ent, config);

  CHECK(ent.get<HasLabel>().label == "fox quick the");
  CHECK(ent.get<HasTooltip>().text == "three two one");
}

// apply_label asks contains_arabic about every label before it decides
// whether shaping is needed, so that scan is part of the steady-state
// cost measured above. It must keep answering the same way.
TEST(arabic_scan_still_finds_arabic) {
  CHECK(!contains_arabic(""));
  CHECK(!contains_arabic("a label that is forty characters long..."));
  CHECK(!contains_arabic("caf\xC3\xA9 \xE2\x80\x94 na\xC3\xAFve"));
  CHECK(contains_arabic("\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7"));
  CHECK(contains_arabic("hello \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7"));
  CHECK(shape_arabic("plain text") == "plain text");
}

int main() {
  return ui_test::run_registered_tests("pseudo locale allocations");
}
