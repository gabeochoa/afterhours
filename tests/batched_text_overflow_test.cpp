#define AFTERHOURS_DEBUG_TEXT_OVERFLOW 1
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static ComponentConfig positioned(float x, float y, float w, float h) {
  return ComponentConfig{}.with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y).with_corner_radius(0)
      .with_skip_grid_snap(true).with_transparent_bg();
}

struct Drawn {
  std::vector<DrawCall> texts;
  std::vector<DrawCall> red;
  bool truncated = false;
  float box_height = 0.f;
};

static Drawn run(bool batched, TextOverflow mode, float w, float h, float fs,
                 const std::string &label) {
  ImmTestHarness harness;
  div(harness.context(), mk(harness.root(), 0),
      positioned(10, 10, w, h).with_label(label)
          .with_font(UIComponent::DEFAULT_FONT, pixels(fs))
          .with_text_overflow(mode));
  if (batched) harness.render_batched(); else harness.render();
  Drawn out;
  out.texts = harness.drawn("text");
  for (const char *op : {"rectangle", "rectangle_rounded"})
    for (auto &c : harness.drawn(op))
      if (c.color.r == 255 && c.color.g == 50 && c.color.b == 50)
        out.red.push_back(c);
  return out;
}

static void check_same_red(const Drawn &a, const Drawn &b) {
  CHECK(a.red.size() == b.red.size());
  for (size_t i = 0; i < a.red.size() && i < b.red.size(); i++) {
    CHECK_APPROX(a.red[i].rect.x, b.red[i].rect.x);
    CHECK_APPROX(a.red[i].rect.y, b.red[i].rect.y);
    CHECK_APPROX(a.red[i].rect.width, b.red[i].rect.width);
    CHECK_APPROX(a.red[i].rect.height, b.red[i].rect.height);
    CHECK(a.red[i].color.a == b.red[i].color.a);
  }
}

static void check_parity(TextOverflow mode, float w, float h, float fs,
                         const std::string &label, bool expect_debug) {
  Drawn imm = run(false, mode, w, h, fs, label);
  Drawn bat = run(true, mode, w, h, fs, label);
  CHECK(imm.texts.size() == 1);
  CHECK(bat.texts.size() == 1);
  if (!imm.texts.empty() && !bat.texts.empty())
    CHECK(imm.texts[0].text == bat.texts[0].text);
  if (expect_debug) {
    CHECK(imm.red.size() == 5); // overlay + 4 border sides
    check_same_red(imm, bat);
  } else {
    CHECK(imm.red.empty());
    CHECK(bat.red.empty());
  }
}

TEST(clip_overflow_parity_150x40) {
  const std::string label = "The quick brown fox jumps over the lazy dog";
  check_parity(TextOverflow::Clip, 150, 40, 16, label, true);
  Drawn imm = run(false, TextOverflow::Clip, 150, 40, 16, label);
  CHECK(!imm.texts.empty() && imm.texts[0].text == label);
}

TEST(clip_overflow_parity_90x34) {
  check_parity(TextOverflow::Clip, 90, 34, 14,
               "Long text in narrow space gets truncated nicely", true);
}

TEST(ellipsis_overflow_parity_150x40) {
  const std::string label = "The quick brown fox jumps over the lazy dog";
  check_parity(TextOverflow::Ellipsis, 150, 40, 16, label, false);
  Drawn imm = run(false, TextOverflow::Ellipsis, 150, 40, 16, label);
  CHECK(!imm.texts.empty() && imm.texts[0].text.size() < label.size());
  CHECK(!imm.texts.empty() &&
        imm.texts[0].text.compare(imm.texts[0].text.size() - 3, 3, "...") == 0);
}

TEST(ellipsis_overflow_parity_90x34) {
  const std::string label = "Long text in narrow space gets truncated nicely";
  check_parity(TextOverflow::Ellipsis, 90, 34, 14, label, false);
  Drawn imm = run(false, TextOverflow::Ellipsis, 90, 34, 14, label);
  CHECK(!imm.texts.empty() && imm.texts[0].text.size() < label.size());
  CHECK(!imm.texts.empty() &&
        imm.texts[0].text.compare(imm.texts[0].text.size() - 3, 3, "...") == 0);
}

TEST(ellipsis_width_is_not_overflow_at_explicit_size) {
  ImmTestHarness h;
  auto &fm = *h.render_font();
  RectangleType box{0, 0, 150, 40};
  auto clip = position_text_ex(fm, "The quick brown fox jumps over", box,
                               TextAlignment::Left, Vector2Type{0, 0}, 16.f,
                               0.f, TextOverflow::Clip, false);
  auto ell = position_text_ex(fm, "The quick brown fox jumps over", box,
                              TextAlignment::Left, Vector2Type{0, 0}, 16.f,
                              0.f, TextOverflow::Ellipsis, false);
  CHECK(!clip.text_fits);
  CHECK(ell.text_fits);
}

// ---------------------------------------------------------------------------
// Large display type in a CSS line box (gaps item 21)
//
// The minimal case is 120px type in the 102px box a mock's
// `line-height: .85` gives it. Measured height is not wrong here: the
// recording stub says 120, raylib's MeasureTextEx says the font size, and
// fontstash says ascent-descent plus line gap -- 120 for Archivo Narrow,
// Atkinson and Roboto alike, whose line gaps are all zero. Capital ink is
// only about 63-75px of that, though, which is why CSS can set leading
// tighter than the font size and still show the word.
//
// What was wrong is that the fit check never heard about a pinned line
// height. Layout sizes a Dim::Text box to with_line_height(), measure_config
// reports it, and both renderers stack rows at it, but position_text_ex
// compared the face's natural line against the box anyway. A caller who
// copied both numbers from the mock therefore got a red indicator on a box
// the library itself had just sized. Without with_line_height() the
// indicator stays: nothing has declared that this text occupies 102px, and
// descenders really can reach past a box that tight.
// ---------------------------------------------------------------------------

static Drawn run_display(bool batched, ComponentConfig config) {
  ImmTestHarness harness;
  auto box = div(harness.context(), mk(harness.root(), 0), config);
  if (batched) harness.render_batched(); else harness.render();
  Drawn out;
  out.texts = harness.drawn("text");
  for (const char *op : {"rectangle", "rectangle_rounded"})
    for (auto &c : harness.drawn(op))
      if (c.color.r == 255 && c.color.g == 50 && c.color.b == 50)
        out.red.push_back(c);
  out.truncated = box.ent().get<HasLabel>().truncated;
  out.box_height = box.ent().get<UIComponent>().rect().height;
  return out;
}

static ComponentConfig display_type(float h, const std::string &label = "FLIGHT") {
  return positioned(10, 10, 500, h).with_label(label)
      .with_font(UIComponent::DEFAULT_FONT, pixels(120));
}

static void check_both(ComponentConfig config, bool expect_debug,
                       size_t expect_texts = 1) {
  Drawn imm = run_display(false, config);
  Drawn bat = run_display(true, config);
  CHECK(imm.texts.size() == expect_texts);
  CHECK(bat.texts.size() == expect_texts);
  CHECK(imm.truncated == bat.truncated);
  if (expect_debug) {
    CHECK(imm.red.size() == 5);
    check_same_red(imm, bat);
  } else {
    CHECK(imm.red.empty());
    CHECK(bat.red.empty());
    CHECK(!imm.truncated);
  }
}

TEST(display_type_without_a_line_height_still_reports_a_tight_box) {
  // 120px of measured line in 102px, and no declaration that the row is
  // 102px. This is the indicator telling the truth, so it stays.
  check_both(display_type(102), true);
  // One pixel short of the measured line is still short.
  check_both(display_type(119), true);
  check_both(display_type(120), false);
}

TEST(display_type_with_a_pinned_line_height_fits_its_css_line_box) {
  check_both(display_type(102).with_line_height(pixels(102)), false);
  // The pinned row is the contract in both directions: a box smaller than
  // the row the caller asked for does not fit, however the face measures.
  check_both(display_type(80).with_line_height(pixels(102)), true);
  check_both(display_type(102).with_line_height(pixels(140)), true);
}

TEST(dim_text_display_box_is_not_flagged_by_the_renderer_that_sized_it) {
  ComponentConfig config = display_type(0).with_line_height(pixels(102));
  config.with_size(ComponentSize{pixels(500), Size{Dim::Text}});
  for (bool batched : {false, true}) {
    Drawn out = run_display(batched, config);
    CHECK_APPROX(out.box_height, 102.f);
    CHECK(out.red.empty());
    CHECK(!out.truncated);
    CHECK(out.texts.size() == 1);
  }
}

TEST(pinned_line_height_covers_every_row_of_a_display_block) {
  // Two 102px rows. The immediate path used to paint an indicator per line
  // rect, so this also pins one indicator for the block, like the batched one.
  check_both(display_type(204, "IS-\nLANDS").with_line_height(pixels(102)),
             false, 2);
  // Undeclared, the second natural row doesn't fit, and the indicator and
  // the truncation both still say so. It draws all the same, clipped by the
  // box's own scissor: dropping a row that partly fits is how a tight label
  // went blank instead of tight.
  check_both(display_type(204, "IS-\nLANDS"), true, 2);
  check_both(display_type(150, "IS-\nLANDS").with_line_height(pixels(102)),
             true, 2);
}

TEST(a_line_height_does_not_silence_a_width_overflow) {
  ComponentConfig config = positioned(10, 10, 200, 102)
                               .with_label("FLIGHT")
                               .with_font(UIComponent::DEFAULT_FONT, pixels(120))
                               .with_line_height(pixels(102));
  check_both(config, true);
}

TEST(a_vertical_inset_is_not_clipping) {
  // The inset cancels out of the centring maths, and the label is scissored
  // to its box rather than to the box less the inset. Charging it reported
  // an exactly-sized box as clipped, which a block already didn't do.
  check_both(display_type(120).with_text_inset(0.f, 5.f), false);
}

int main() { return ui_test::run_registered_tests("batched text overflow"); }
