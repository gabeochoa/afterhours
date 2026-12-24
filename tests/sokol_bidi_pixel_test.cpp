// Mixed-direction labels on headless Metal, with a real font.
//
// bidi_test holds the algorithm to exact strings and x positions, but a
// recording backend can't show that the glyphs landed there, or that the
// face has them at all. This renders coloured runs through both UI
// renderers and reads the ink back: English, Arabic and English again have
// to come out in that order across the row, and an Arabic paragraph has to
// put its first words at the right.
//
// Arial is the system face with Latin, Hebrew, Arabic and the presentation
// forms in one file. The cmap gets checked before anything is asserted, so
// a machine without the coverage skips instead of grading tofu.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include "ui_test_harness.h"
#include <afterhours/src/font_coverage.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr const char *kArial = "/System/Library/Fonts/Supplemental/Arial.ttf";

bool covered() {
  font_coverage::Ranges ranges;
  if (!font_coverage::parse_file(kArial, ranges))
    return false;
  const auto has = [&](uint32_t cp) {
    return std::any_of(ranges.begin(), ranges.end(), [&](auto r) {
      return cp >= r.first && cp <= r.second;
    });
  };
  // Latin, Hebrew, Arabic, a presentation form, the lam-alef ligature and
  // Arabic-Indic digits.
  for (uint32_t cp : {0x41u, 0x5D0u, 0x5E9u, 0x645u, 0x661u, 0xFEE1u,
                      0xFEFBu, 0xFE8Eu})
    if (!has(cp))
      return false;
  return true;
}

Font arial() {
  static Font font = load_font_from_file(kArial, 128);
  return font;
}

struct Frame {
  std::optional<RGBACapture> capture;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
};

TextSpan span(std::string text, Color color) {
  TextSpan out;
  out.text = std::move(text);
  out.color = color;
  return out;
}

Frame render(bool batched, std::vector<TextSpan> runs,
             TextOverflow overflow = TextOverflow::Clip, float w = 720.f) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(w), pixels(220)})
          .with_absolute_position(30, 30)
          .with_corner_radius(0)
          .with_skip_grid_snap(true)
          .with_transparent_bg()
          .with_styled_label(std::move(runs))
          .with_font(UIComponent::DEFAULT_FONT, pixels(40))
          .with_alignment(TextAlignment::Left)
          .with_text_overflow(overflow));
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, arial());
  fonts.load_font(UIComponent::UNSET_FONT, arial());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  Frame frame;
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(frame.capture.has_value());
  return frame;
}

struct Ink {
  int left = 1 << 20, right = -1, top = 1 << 20, bottom = -1, count = 0;
};

Ink ink_of(const Frame &frame, int channel) {
  Ink ink;
  if (!frame.capture)
    return ink;
  for (int y = 0; y < frame.capture->height; ++y)
    for (int x = 0; x < frame.capture->width; ++x) {
      const Color c = frame.pixel(x, y);
      const int v[3] = {c.r, c.g, c.b};
      if (v[channel] < 90 || v[channel] < v[(channel + 1) % 3] + 50 ||
          v[channel] < v[(channel + 2) % 3] + 50)
        continue;
      ink.left = std::min(ink.left, x);
      ink.right = std::max(ink.right, x);
      ink.top = std::min(ink.top, y);
      ink.bottom = std::max(ink.bottom, y);
      ink.count++;
    }
  return ink;
}

const Color kRed{240, 60, 60, 255};
const Color kGreen{60, 220, 90, 255};
const Color kBlue{80, 140, 255, 255};

} // namespace

TEST(english_arabic_english_lands_in_that_order) {
  if (!covered()) {
    printf("        SKIP: no Arial coverage for Arabic and Hebrew\n");
    return;
  }
  for (bool batched : {false, true}) {
    const Frame frame = render(batched, {span("Deploy ", kRed),
                                         span("مرحبا بالعالم", kGreen),
                                         span(" tonight", kBlue)});
    const Ink red = ink_of(frame, 0), green = ink_of(frame, 1),
              blue = ink_of(frame, 2);
    fprintf(stderr, "        %s red %d..%d green %d..%d blue %d..%d\n",
            batched ? "batched" : "imm", red.left, red.right, green.left,
            green.right, blue.left, blue.right);
    CHECK(red.count > 200 && green.count > 200 && blue.count > 200);
    CHECK(red.right < green.left + 4);
    CHECK(green.right < blue.left + 4);
    // One row, so the Arabic isn't sitting on a line of its own.
    CHECK(std::abs(green.top - red.top) < 40);
  }
}

TEST(an_arabic_paragraph_puts_its_first_words_at_the_right) {
  if (!covered())
    return;
  for (bool batched : {false, true}) {
    const Frame frame = render(batched, {span("مرحبا ", kRed),
                                         span("src/ui.h", kGreen),
                                         span(" الآن", kBlue)});
    const Ink red = ink_of(frame, 0), green = ink_of(frame, 1),
              blue = ink_of(frame, 2);
    fprintf(stderr, "        %s first %d..%d path %d..%d last %d..%d\n",
            batched ? "batched" : "imm", red.left, red.right, green.left,
            green.right, blue.left, blue.right);
    CHECK(red.count > 150 && green.count > 150 && blue.count > 100);
    CHECK(blue.right < green.left + 4);
    CHECK(green.right < red.left + 4);
  }
}

TEST(hebrew_draws_and_a_wrapped_paragraph_keeps_its_rows) {
  if (!covered())
    return;
  const Frame hebrew = render(false, {span("Say ", kRed),
                                      span("שלום עולם", kGreen),
                                      span(" now ١٢٣", kBlue)});
  const Ink red = ink_of(hebrew, 0), green = ink_of(hebrew, 1),
            blue = ink_of(hebrew, 2);
  CHECK(red.count > 100 && green.count > 150 && blue.count > 100);
  CHECK(red.right < green.left + 4);
  CHECK(green.right < blue.left + 4);

  // Wrapped: the first words are on the first row in both renderers, which
  // reversing the paragraph before wrapping would not manage.
  for (bool batched : {false, true}) {
    const Frame frame =
        render(batched,
               {span("Deploy ", kRed), span("مرحبا بالعالم اليوم", kGreen),
                span(" tonight again", kBlue)},
               TextOverflow::Wrap, 340.f);
    const Ink first = ink_of(frame, 0), middle = ink_of(frame, 1),
              last = ink_of(frame, 2);
    fprintf(stderr, "        wrapped %s red y %d..%d green %d..%d blue %d..%d\n",
            batched ? "batched" : "imm", first.top, first.bottom, middle.top,
            middle.bottom, last.top, last.bottom);
    CHECK(first.count > 150 && middle.count > 300 && last.count > 150);
    CHECK(first.top <= middle.top + 6);
    CHECK(last.bottom >= middle.bottom - 6);
    CHECK(last.top > first.top);
  }
}

TEST(the_editors_keep_logical_text_and_tell_rows_their_direction) {
  ui_test::ImmTestHarness h;
  std::string area_text = "مرحبا بالعالم src/ui/label.h الآن جاهز للعمل اليوم";
  std::string field_text = "Deploy مرحبا tonight";
  Entity *area = nullptr;
  for (int frame = 0; frame < 2; ++frame) {
    h.begin_frame();
    auto r = afterhours::text_input::text_area(
        h.context(), mk(h.root(), 0), area_text,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(260), pixels(180)})
            .with_font(UIComponent::DEFAULT_FONT, pixels(20))
            .with_line_height(pixels(24))
            .with_word_wrap(true));
    area = &r.ent();
    afterhours::text_input::text_input(
        h.context(), mk(h.root(), 1), field_text,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(320), pixels(44)})
            .with_font_size(20.f));
    h.layout_only();
  }
  CHECK(area_text == "مرحبا بالعالم src/ui/label.h الآن جاهز للعمل اليوم");
  CHECK(field_text == "Deploy مرحبا tonight");
  int rows = 0, rtl_rows = 0;
  bool field_logical = false;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponentDebug>() || !e->has<HasLabel>())
      continue;
    const std::string name = e->get<UIComponentDebug>().name();
    if (name == "text_area_line") {
      rows++;
      rtl_rows +=
          e->get<HasLabel>().text_direction == TextDirection::RightToLeft;
    }
    if (name == "text_input_field")
      field_logical = e->get<HasLabel>().label == field_text;
  }
  fprintf(stderr, "        text_area rows=%d rtl=%d\n", rows, rtl_rows);
  CHECK(rows > 1);
  CHECK(rtl_rows == rows);
  CHECK(field_logical);
  CHECK(area && area->has<afterhours::text_input::HasTextAreaState>());
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  config.title = "bidi pixel test";
  if (!graphics::init(config)) {
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const int result = ui_test::run_registered_tests("sokol bidi pixels");
  graphics::shutdown();
  return result;
}
