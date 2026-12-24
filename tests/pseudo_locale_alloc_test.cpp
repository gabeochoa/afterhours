// Long text must cost no more allocations than short when pseudo is off.
// Delta, not absolute: counts depend on stdlib growth policy.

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

// Operator-new calls on frames 2..100 (frame 1 warms capacity).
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

} // namespace

TEST(none_long_text_costs_no_more_than_short) {
  PseudoGuard guard(PseudoLocale::None);
  const Color red{255, 0, 0, 255}, green{0, 255, 0, 255};
  const auto config = [](const char *label, const char *tip = "",
                         std::vector<TextSpan> spans = {}) {
    ComponentConfig c;
    c.with_label(label);
    if (*tip) c.with_tooltip(tip);
    c.styled_label = std::move(spans);
    return c;
  };
  const std::pair<const char *, std::pair<ComponentConfig, ComponentConfig>>
      arms[] = {
          {"label",
           {config("ten chars."),
            config("a label that is forty characters long...")}},
          {"tooltip",
           {config("ten chars.", "tooltip ok"),
            config("ten chars.", "a tooltip that is forty characters long.")}},
          {"spans",
           {config("ten chars.", "",
                   {span("Save ", red), span("changes", green)}),
            config("ten chars.", "",
                   {span("a styled run that is well past the small string buffer", red),
                    span("another styled run also past the small buffer limit", green)})}}};
  for (const auto &[name, pair] : arms) {
    const auto short_allocs = steady_allocs(pair.first);
    const auto long_allocs = steady_allocs(pair.second);
    std::printf("  %s frames 2..100: short %zu, long %zu\n", name,
                short_allocs, long_allocs);
    CHECK(long_allocs <= short_allocs);
  }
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
