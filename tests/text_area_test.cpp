// text_area_test.cpp
// D26: text_area never word-wrapped. It hand-split the text on '\n' and
// ignored the word_wrap config entirely, so a chat composer's long message ran
// off the right edge -- while a plain label with TextOverflow::Wrap, three
// files over, wrapped correctly through the shared primitive.
//
// The hard part of wrapping an EDITABLE block is not the breaking, it is the
// mapping: the cursor is a byte offset into the source, and a soft break
// consumes the space it broke at, so visual line k does not start at a
// position arithmetic can predict. TextLayoutCache owns that mapping and is
// what these pin.
//
// Recording backend with measure = chars * 10, so every offset below is
// arithmetic rather than a number read back off the implementation.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/text_input/text_area.h>
#include <afterhours/src/plugins/ui/text_input/text_layout.h>

#include <string>
#include <string_view>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;

namespace {
constexpr float CHAR_W = 10.f;
constexpr float LINE_H = 20.f;

float measure(std::string_view s) {
  return static_cast<float>(s.size()) * CHAR_W;
}

// Build a layout over `text`, wrapped to `chars` characters' worth of width.
ti::TextLayoutCache layout(const std::string &text, float chars) {
  ti::TextLayoutCache c;
  c.rebuild(text, chars * CHAR_W, LINE_H, measure);
  return c;
}

// The text each visual line covers, sliced back out of the source. If the
// offsets are wrong this is the assertion that shows it.
std::string at(const ti::TextLayoutCache &c, const std::string &src,
               size_t i) {
  return c.line_text(src, i);
}
} // namespace

// ---------------------------------------------------------------------------
// Breaking
// ---------------------------------------------------------------------------

TEST(no_wrap_needed_is_one_line) {
  const std::string src = "hello";
  auto c = layout(src, 20.f);
  CHECK(c.line_count() == 1);
  CHECK(at(c, src, 0) == "hello");
  CHECK_APPROX(c.total_height(), LINE_H);
}

// The whole point: a long line breaks at a space instead of running off.
TEST(a_long_line_soft_wraps) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f); // "hello world" is exactly 11
  CHECK(c.line_count() == 2);
  CHECK(at(c, src, 0) == "hello world");
  CHECK(at(c, src, 1) == "again");
}

// Hard breaks survive wrapping, including the blank line from '\n\n'.
TEST(hard_breaks_are_kept_and_blank_lines_occupy_a_row) {
  const std::string src = "a\n\nb";
  auto c = layout(src, 40.f);
  CHECK(c.line_count() == 3);
  CHECK(at(c, src, 0) == "a");
  CHECK(at(c, src, 1) == "");
  CHECK(at(c, src, 2) == "b");
  CHECK_APPROX(c.total_height(), LINE_H * 3.f);
}

// Zero wrap width means "do not soft wrap", NOT "one single line" -- hard
// breaks still break, which is what an unwrapped multi-line field shows.
TEST(zero_wrap_width_still_honours_hard_breaks) {
  const std::string src = "aaaaaaaaaa bbbbbbbbbb\nc";
  ti::TextLayoutCache c;
  c.rebuild(src, 0.f, LINE_H, measure);
  CHECK(c.line_count() == 2);
  CHECK(at(c, src, 0) == "aaaaaaaaaa bbbbbbbbbb");
  CHECK(at(c, src, 1) == "c");
}

TEST(empty_text_is_still_one_line) {
  auto c = layout("", 20.f);
  CHECK(c.line_count() == 1);
  CHECK(c.line(0).length == 0);
  CHECK_APPROX(c.total_height(), LINE_H);
}

// ---------------------------------------------------------------------------
// Source offsets -- the part the renderer never needs and the editor cannot
// work without.
// ---------------------------------------------------------------------------

// A soft break eats the space, so line 1 starts one PAST the end of line 0.
// Getting this wrong puts the caret a character off on every wrapped line.
TEST(soft_wrap_offsets_skip_the_consumed_space) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f);
  CHECK(c.line(0).source_offset == 0);
  CHECK(c.line(0).length == 11);
  CHECK(c.line(1).source_offset == 12); // 11 + the consumed ' '
  CHECK(src.substr(12) == "again");
}

// The same for a hard break: the '\n' is not part of either line.
TEST(hard_break_offsets_skip_the_newline) {
  const std::string src = "ab\ncd";
  auto c = layout(src, 40.f);
  CHECK(c.line(0).source_offset == 0);
  CHECK(c.line(0).length == 2);
  CHECK(c.line(1).source_offset == 3);
  CHECK(c.line(1).length == 2);
}

// Leading indentation is content, not a break, so it must survive with its
// offsets intact.
TEST(leading_whitespace_is_preserved_with_its_offsets) {
  const std::string src = "a\n    indented";
  auto c = layout(src, 40.f);
  CHECK(c.line_count() == 2);
  CHECK(at(c, src, 1) == "    indented");
  CHECK(c.line(1).source_offset == 2);
}

// ---------------------------------------------------------------------------
// offset -> (row, column)
// ---------------------------------------------------------------------------

TEST(line_at_offset_finds_the_containing_line) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f);
  CHECK(c.line_at_offset(0) == 0);
  CHECK(c.line_at_offset(5) == 0);
  CHECK(c.line_at_offset(12) == 1);
  CHECK(c.line_at_offset(17) == 1);
}

// The old implementation used a half-open containment test, so an offset
// sitting exactly at a line end matched NO line and fell through to the last
// one. That is where the caret sits every time you press End or type to the
// wrap point, so it would have jumped to the bottom of the field.
TEST(an_offset_at_a_line_end_stays_on_that_line) {
  const std::string src = "aa bb cc dd";
  auto c = layout(src, 5.f); // "aa bb" | "cc dd"
  CHECK(c.line_count() == 2);
  CHECK(c.line_at_offset(5) == 0); // end of line 0, not line 1 and not last
  CHECK(c.column_at_offset(5) == 5);
}

TEST(column_at_offset_is_relative_to_the_line) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f);
  CHECK(c.column_at_offset(3) == 3);
  CHECK(c.column_at_offset(12) == 0); // first byte of line 1
  CHECK(c.column_at_offset(14) == 2);
}

// A cursor at the very end of the text belongs to the last line.
TEST(offset_at_end_of_text_is_on_the_last_line) {
  const std::string src = "ab\ncd";
  auto c = layout(src, 40.f);
  CHECK(c.line_at_offset(src.size()) == 1);
  CHECK(c.column_at_offset(src.size()) == 2);
}

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

TEST(line_at_y_maps_pixels_to_rows_and_clamps) {
  const std::string src = "a\nb\nc";
  auto c = layout(src, 40.f);
  CHECK(c.line_at_y(0.f, LINE_H) == 0);
  CHECK(c.line_at_y(LINE_H + 1.f, LINE_H) == 1);
  CHECK(c.line_at_y(-50.f, LINE_H) == 0);    // above clamps to the first
  CHECK(c.line_at_y(9999.f, LINE_H) == 2);   // below clamps to the last
}

TEST(y_position_advances_by_line_height) {
  const std::string src = "a\nb\nc";
  auto c = layout(src, 40.f);
  CHECK_APPROX(c.line(0).y_position, 0.f);
  CHECK_APPROX(c.line(1).y_position, LINE_H);
  CHECK_APPROX(c.line(2).y_position, LINE_H * 2.f);
  CHECK_APPROX(c.y_for_offset(4), LINE_H * 2.f);
}

// max_width drives auto-grow and the horizontal extent, so it has to be the
// widest LINE, not the width of the whole text.
TEST(max_width_is_the_widest_line) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f);
  CHECK_APPROX(c.max_width(), 11.f * CHAR_W);
}

// ===========================================================================
// The widget itself
//
// Without a FontManager the widget measures at size * 0.5 per byte, which is
// the same stub the cases above use -- so these predict row counts rather than
// reading them back.
// ===========================================================================

namespace {
constexpr float WIDGET_FONT = 20.f; // -> 10px per byte, as above

// text_area lays out from the PREVIOUS frame's wrap, so a single frame never
// exercises auto-grow. Run two, like a real app does.
void two_frames(ImmTestHarness &h, const std::function<void()> &emit) {
  for (int i = 0; i < 2; i++) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
}

int count_line_divs() {
  int n = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "text_area_line")
      n++;
  }
  return n;
}

ComponentConfig area_config(float w, float h) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_font(UIComponent::DEFAULT_FONT, WIDGET_FONT)
      .with_line_height(pixels(LINE_H));
}
} // namespace

// The gap in one test: text_area stored word_wrap and never read it, so a long
// message stayed on one row and ran off the right edge.
TEST(a_long_message_wraps_onto_several_rows) {
  ImmTestHarness h;
  std::string text = "the quick brown fox jumps over the lazy dog";
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text, area_config(200.f, 200.f));
  });
  CHECK(count_line_divs() > 1);
}

// Pins that the test above measures wrapping and not the field being small:
// same text, same box, wrapping off -> a single row.
TEST(word_wrap_off_leaves_one_row_per_source_line) {
  ImmTestHarness h;
  std::string text = "the quick brown fox jumps over the lazy dog";
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text,
              area_config(200.f, 200.f).with_word_wrap(false));
  });
  CHECK(count_line_divs() == 1);
}

// ---------------------------------------------------------------------------
// Auto-grow
// ---------------------------------------------------------------------------

namespace {
float grown_height(const std::string &content, size_t max_lines) {
  ImmTestHarness h;
  std::string text = content;
  UIComponent *field = nullptr;
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text,
              area_config(200.f, LINE_H)
                  .with_auto_grow()
                  .with_max_lines(max_lines));
  });
  field = h.find("text_area_field");
  return field ? field->rect().height : -1.f;
}
} // namespace

TEST(auto_grow_height_follows_the_row_count) {
  const float one = grown_height("short", 0);
  const float three = grown_height("a\nb\nc", 0);
  ui_test::check(one > 0.f && three > 0.f, "both laid out", __FILE__, __LINE__);
  // Two extra rows of content is two extra rows of height, padding unchanged.
  CHECK_APPROX(three - one, LINE_H * 2.f);
}

// A grown field is exactly tall enough for its content, so it must not also be
// scrolled. It was: the viewport came from the PREVIOUS frame's height, which
// is a row behind while growing, so the field scrolled to reach a caret that
// was already on screen and showed only the last row.
TEST(a_grown_field_is_not_also_scrolled) {
  ImmTestHarness h;
  std::string text = "a\nb\nc";
  Entity *area = nullptr;
  two_frames(h, [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, LINE_H).with_auto_grow());
    area = &r.ent();
  });
  ui_test::check(area != nullptr && area->has<ti::HasTextAreaState>(),
                 "state exists", __FILE__, __LINE__);
  if (area && area->has<ti::HasTextAreaState>())
    CHECK_APPROX(area->get<ti::HasTextAreaState>().scroll_offset_y, 0.f);
}

// Unbounded growth would push a composer over the whole window, so max_lines
// caps it and the field scrolls past that.
TEST(auto_grow_stops_at_max_lines) {
  const float capped = grown_height("a\nb\nc\nd\ne\nf\ng\nh", 3);
  const float three = grown_height("a\nb\nc", 3);
  CHECK_APPROX(capped, three);
}

// ---------------------------------------------------------------------------
// rows() / capped_rows() -- the count auto-grow used to keep to itself, so
// an app drawing the box around the field read layout_cache directly.
// ---------------------------------------------------------------------------

namespace {
// One frame of an auto-growing field; returns its state.
ti::HasTextAreaState *area_frame(ImmTestHarness &h, std::string &text,
                                 size_t max_lines = 0) {
  ti::HasTextAreaState *state = nullptr;
  h.begin_frame();
  auto r = text_area(
      h.context(), mk(h.root(), 0), text,
      area_config(200.f, LINE_H).with_auto_grow().with_max_lines(max_lines));
  state = &r.ent().get<ti::HasTextAreaState>();
  h.layout_only();
  return state;
}
} // namespace

TEST(rows_counts_wraps_where_line_count_counts_source_lines) {
  ImmTestHarness h;
  std::string text = "the quick brown fox jumps over the lazy dog";
  auto *state = area_frame(h, text);
  CHECK(state->line_count() == 1);
  CHECK(state->rows() > 1);
  // No cap configured, so the capped count is the count.
  CHECK(state->capped_rows() == state->rows());
}

TEST(rows_and_capped_rows_are_exact_on_hard_breaks) {
  ImmTestHarness h;
  std::string text = "a\nb\nc\nd\ne\nf\ng\nh";
  auto *state = area_frame(h, text, 3);
  CHECK(state->rows() == 8);
  CHECK(state->capped_rows() == 3);
}

TEST(rows_is_one_for_empty_and_before_the_first_call) {
  ti::HasTextAreaState unwrapped("a\nb\nc");
  CHECK(unwrapped.rows() == 1);
  CHECK(unwrapped.capped_rows() == 1);

  ImmTestHarness h;
  std::string text;
  auto *state = area_frame(h, text, 5);
  CHECK(state->rows() == 1);
  CHECK(state->capped_rows() == 1);
}

TEST(capped_rows_is_one_for_a_single_line_field) {
  ImmTestHarness h;
  std::string text = "a\nb\nc";
  ti::HasTextAreaState *state = nullptr;
  h.begin_frame();
  auto r = text_area(h.context(), mk(h.root(), 0), text,
                     area_config(200.f, LINE_H).with_single_line());
  state = &r.ent().get<ti::HasTextAreaState>();
  h.layout_only();
  CHECK(state->capped_rows() == 1);
}

// The timing contract: the wrap rebuilds inside the call, auto-grow sizes
// from the cache on entry. On the frame the text grows, rows() already says
// three while the field is still one row tall; next frame they agree, which
// is what lets chrome sized from last frame's read match the field.
TEST(rows_leads_auto_grow_by_one_frame_on_a_change) {
  ImmTestHarness h;
  std::string text = "a";
  auto *state = area_frame(h, text);
  const float one_row = h.find("text_area_field")->rect().height;
  CHECK(state->rows() == 1);

  text = "a\nb\nc";
  state = area_frame(h, text);
  CHECK(state->rows() == 3);
  CHECK_APPROX(h.find("text_area_field")->rect().height, one_row);

  state = area_frame(h, text);
  CHECK(state->rows() == 3);
  CHECK_APPROX(h.find("text_area_field")->rect().height - one_row,
               LINE_H * 2.f);
}

// ---------------------------------------------------------------------------
// Enter vs Shift+Enter
// ---------------------------------------------------------------------------

namespace {
// Focus the field, then press Enter with shift optionally held.
std::string after_enter(bool submit_on_enter, bool shift, bool *submitted) {
  ImmTestHarness h;
  std::string text = "ab";
  auto emit = [&] {
    auto cfg = area_config(200.f, 100.f);
    if (submit_on_enter)
      cfg.with_submit_on_enter();
    auto r = text_area(h.context(), mk(h.root(), 0), text, cfg);
    r.ent().template addComponentIfMissing<ti::HasTextInputListener>();
    r.ent().template get<ti::HasTextInputListener>().on_submit =
        [submitted](Entity &) { *submitted = true; };
  };

  h.begin_frame();
  emit();
  h.layout_only();
  if (UIComponent *f = h.find("text_area_field"))
    h.context().focus_id = f->id;

  testing::input_injector::reset_all();
  if (shift)
    testing::input_injector::set_key_held(keys::LEFT_SHIFT);
  // pressed() reads last_action, not the held-actions bitset.
  h.context().last_action = ui_test::TestInputAction::WidgetPress;

  h.begin_frame();
  emit();
  h.layout_only();
  testing::input_injector::reset_all();
  return text;
}
} // namespace

// The default is unchanged: a text area is a text area, Enter breaks the line.
TEST(enter_breaks_the_line_by_default) {
  bool submitted = false;
  const std::string out = after_enter(false, false, &submitted);
  CHECK(out.find('\n') != std::string::npos);
  CHECK(!submitted);
}

TEST(caret_blink_uses_seconds_and_is_steady_under_instant) {
  ti::HasTextAreaState s{std::string("ab")};
  CHECK(ti::update_blink(s, 0.2f));
  CHECK(ti::update_blink(s, 0.2f));
  CHECK(!ti::update_blink(s, 0.2f));
  motion::set_instant(true);
  ti::HasTextAreaState s2{std::string("ab")};
  bool steady = true;
  for (int i = 0; i < 10; ++i) steady &= ti::update_blink(s2, 0.2f);
  motion::set_instant(false);
  CHECK(steady);
}

TEST(enter_replaces_selection_and_is_one_undo_step) {
  ImmTestHarness h;
  std::string text = "abcd";
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text, area_config(200.f, 100.f));
    area = &r.ent();
  };
  h.begin_frame(); emit(); h.layout_only();
  if (UIComponent *f = h.find("text_area_field")) h.context().focus_id = f->id;
  CHECK(area && area->has<ti::HasTextAreaState>());
  if (!area || !area->has<ti::HasTextAreaState>()) return;
  auto &s = area->get<ti::HasTextAreaState>();
  s.cursor_position = 2;
  s.selection_anchor = 0;
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  h.begin_frame(); emit(); h.layout_only();
  CHECK(text == "\ncd");
  CHECK(s.undo());
  CHECK(s.text() == "abcd");
}

// Chat-composer mode: Enter sends and must NOT leave a newline behind, or the
// draft the app reads back has a stray break in it.
TEST(submit_on_enter_sends_without_breaking) {
  bool submitted = false;
  const std::string out = after_enter(true, false, &submitted);
  CHECK(submitted);
  CHECK(out.find('\n') == std::string::npos);
}

// ...and Shift+Enter still breaks, which is the whole point of the pairing.
TEST(shift_enter_still_breaks_when_submitting_on_enter) {
  bool submitted = false;
  const std::string out = after_enter(true, true, &submitted);
  CHECK(out.find('\n') != std::string::npos);
  CHECK(!submitted);
}

namespace {
std::string after_single_line_enter(bool shift, bool *submitted) {
  ImmTestHarness h;
  std::string text = "ab";
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, 100.f).with_single_line());
    r.ent().template addComponentIfMissing<ti::HasTextInputListener>();
    r.ent().template get<ti::HasTextInputListener>().on_submit =
        [submitted](Entity &) { *submitted = true; };
  };
  h.begin_frame(); emit(); h.layout_only();
  if (UIComponent *f = h.find("text_area_field"))
    h.context().focus_id = f->id;
  testing::input_injector::reset_all();
  if (shift) testing::input_injector::set_key_held(keys::LEFT_SHIFT);
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  h.begin_frame(); emit(); h.layout_only();
  testing::input_injector::reset_all();
  return text;
}
} // namespace

TEST(single_line_enter_submits_without_breaking) {
  bool submitted = false;
  const std::string out = after_single_line_enter(false, &submitted);
  CHECK(submitted);
  CHECK(out == "ab");
}
TEST(single_line_shift_enter_also_submits) {
  bool submitted = false;
  const std::string out = after_single_line_enter(true, &submitted);
  CHECK(submitted);
  CHECK(out == "ab");
}
TEST(single_line_does_not_wrap_long_text) {
  ImmTestHarness h;
  std::string text = "the quick brown fox jumps over the lazy dog";
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text,
              area_config(200.f, 200.f).with_single_line());
  });
  CHECK(count_line_divs() == 1);
}
TEST(single_line_paste_maps_breaks_to_spaces) {
  ti::HasTextAreaState s;
  s.storage.insert(0, "ab");
  s.cursor_position = 2;
  s.area_config.single_line = true;
  ti::insert_pasted_text(s, "x\ny\tz");
  CHECK(s.text() == "abx y z");
}

// ---------------------------------------------------------------------------
// Clipping
// ---------------------------------------------------------------------------

// Rows past the bottom of a fixed field must not paint over what sits below.
TEST(the_field_clips_its_rows) {
  ImmTestHarness h;
  std::string text = "a\nb\nc\nd\ne\nf\ng\nh";
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text, area_config(200.f, 40.f));
  });
  Entity *field = nullptr;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "text_area_field")
      field = e.get();
  }
  ui_test::check(field != nullptr, "the field exists", __FILE__, __LINE__);
  if (field)
    CHECK(field->has<HasClipChildren>());
}

// ---------------------------------------------------------------------------
// Keyboard controls
//
// Driven through the widget, not the helpers, because the wiring is the part
// that was missing -- move_cursor_word_left and friends already existed and
// text_area simply never called any of them.
// ---------------------------------------------------------------------------

namespace {
// Focus a text_area holding `start`, fire `action`, return the resulting state.
// Two emits: the widget needs a laid-out frame before its wrap is real.
ti::HasTextAreaState *press(ImmTestHarness &h, std::string &text,
                            ui_test::TestInputAction action,
                            size_t cursor_at, bool wrap = true) {
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, 200.f).with_word_wrap(wrap));
    area = &r.ent();
  };
  h.begin_frame();
  emit();
  h.layout_only();
  if (UIComponent *f = h.find("text_area_field"))
    h.context().focus_id = f->id;
  if (area && area->has<ti::HasTextAreaState>())
    area->get<ti::HasTextAreaState>().cursor_position = cursor_at;

  h.context().last_action = action;
  h.begin_frame();
  emit();
  h.layout_only();
  return area && area->has<ti::HasTextAreaState>()
             ? &area->get<ti::HasTextAreaState>()
             : nullptr;
}
} // namespace

namespace {
ti::HasTextAreaState *press_cfg(ImmTestHarness &h, std::string &text,
                                ui_test::TestInputAction action,
                                size_t cursor_at, ComponentConfig cfg) {
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text, cfg);
    area = &r.ent();
  };
  h.begin_frame();
  emit();
  h.layout_only();
  if (UIComponent *f = h.find("text_area_field"))
    h.context().focus_id = f->id;
  if (area && area->has<ti::HasTextAreaState>())
    area->get<ti::HasTextAreaState>().cursor_position = cursor_at;
  h.context().last_action = action;
  h.begin_frame();
  emit();
  h.layout_only();
  return area && area->has<ti::HasTextAreaState>()
             ? &area->get<ti::HasTextAreaState>()
             : nullptr;
}
} // namespace

TEST(alt_left_moves_a_word_back) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  auto *s = press(h, text, ui_test::TestInputAction::TextWordLeft, 16);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s)
    CHECK(s->cursor_position == 11); // start of "gamma"
}

TEST(alt_right_moves_a_word_forward) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  auto *s = press(h, text, ui_test::TestInputAction::TextWordRight, 0);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s)
    CHECK(s->cursor_position == 5); // end of "alpha"
}

// Word motion with a selection collapses to its near edge, like character
// motion does -- it must not jump a word from the caret and drop the
// selection (hanabi #260; text_input already behaved this way).
TEST(word_motion_collapses_a_selection_to_its_near_edge) {
  auto run = [](ImmTestHarness &h, ui_test::TestInputAction action) {
    std::string text = "alpha beta gamma delta";
    Entity *area = nullptr;
    auto emit = [&] {
      auto r = text_area(h.context(), mk(h.root(), 0), text,
                         area_config(200.f, 200.f).with_word_wrap(true));
      area = &r.ent();
    };
    h.begin_frame();
    emit();
    h.layout_only();
    // h.find searches the global collection, which still holds the first
    // run's field; scan this harness's own collection for its field.
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == "text_area_field")
        h.context().focus_id = e->id;
    if (area && area->has<ti::HasTextAreaState>()) {
      auto &s = area->get<ti::HasTextAreaState>();
      s.selection_anchor = 6;   // start of "beta"
      s.cursor_position = 16;   // end of "gamma"
    }
    h.context().last_action = action;
    h.begin_frame();
    emit();
    h.layout_only();
    return area && area->has<ti::HasTextAreaState>()
               ? &area->get<ti::HasTextAreaState>()
               : nullptr;
  };
  ImmTestHarness h_left;
  auto *left = run(h_left, ui_test::TestInputAction::TextWordLeft);
  ui_test::check(left != nullptr, "state exists", __FILE__, __LINE__);
  if (left) {
    CHECK(left->cursor_position == 6);
    CHECK(!left->has_selection());
  }
  ImmTestHarness h_right;
  auto *right = run(h_right, ui_test::TestInputAction::TextWordRight);
  ui_test::check(right != nullptr, "state exists", __FILE__, __LINE__);
  if (right) {
    CHECK(right->cursor_position == 16);
    CHECK(!right->has_selection());
  }
}

TEST(placeholder_is_drawn_only_while_the_field_is_empty) {
  auto count_placeholders = [] {
    int n = 0;
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == "text_area_placeholder")
        ++n;
    return n;
  };
  ImmTestHarness h;
  std::string text;
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text,
              area_config(200.f, 100.f).with_placeholder("Type here"));
  });
  // Each two_frames builds a fresh tree in this harness and the old one
  // stays in the collection, so compare counts, not existence.
  const int empty_count = count_placeholders();
  CHECK(empty_count == 1);
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "text_area_placeholder" &&
        e->has<HasLabel>())
      CHECK(e->get<HasLabel>().label == "Type here");

  text = "x";
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text,
              area_config(200.f, 100.f).with_placeholder("Type here"));
  });
  CHECK(count_placeholders() == empty_count);
}

TEST(placeholder_color_overrides_the_muted_default) {
  const Color hint{140, 140, 166, 255};
  auto placeholder_color = [&](bool themed) {
    ImmTestHarness h;
    std::string text;
    two_frames(h, [&] {
      auto cfg = area_config(200.f, 100.f).with_placeholder("Type here");
      if (themed)
        cfg.with_placeholder_color(hint);
      text_area(h.context(), mk(h.root(), 0), text, std::move(cfg));
    });
    Color got{1, 2, 3, 4};
    bool found = false;
    for (const auto &e :
         UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == "text_area_placeholder" &&
          e->has<HasLabel>() &&
          e->get<HasLabel>().explicit_text_color.has_value()) {
        got = *e->get<HasLabel>().explicit_text_color;
        found = true;
      }
    return found ? got : Color{5, 6, 7, 8};
  };

  const Color themed = placeholder_color(true);
  CHECK(themed.r == hint.r && themed.g == hint.g && themed.b == hint.b &&
        themed.a == hint.a);

  const Color muted = Theme{}.font_muted;
  const Color plain = placeholder_color(false);
  CHECK(plain.r == muted.r && plain.g == muted.g && plain.b == muted.b &&
        plain.a == muted.a);
}

TEST(caller_background_replaces_the_default_field_fill) {
  auto field_color = [](ComponentConfig cfg) {
    ImmTestHarness h;
    std::string text = "hi";
    two_frames(h, [&] {
      text_area(h.context(), mk(h.root(), 0), text, std::move(cfg));
    });
    UIComponent *f = h.find("text_area_field");
    if (!f)
      return Color{1, 2, 3, 4};
    auto &e = UICollectionHolder::getEntityForID(f->id).asE();
    return e.has<HasColor>() ? e.get<HasColor>().color() : Color{1, 2, 3, 4};
  };
  const Color custom{200, 40, 90, 255};
  const Color got = field_color(
      area_config(200.f, 100.f).with_custom_background(custom));
  CHECK(got.r == custom.r && got.g == custom.g && got.b == custom.b &&
        got.a == custom.a);
  const Color transparent =
      field_color(area_config(200.f, 100.f).with_transparent_bg());
  CHECK(transparent.a == 0);
}

TEST(focused_field_gets_the_accent_border) {
  ImmTestHarness h;
  std::string text = "hi";
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, 100.f));
    area = &r.ent();
  };
  h.begin_frame();
  emit();
  h.layout_only();
  Entity *field = nullptr;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "text_area_field")
      field = e.get();
  ui_test::check(field != nullptr, "the field exists", __FILE__, __LINE__);
  if (!field)
    return;
  h.context().focus_id = field->id;
  h.begin_frame();
  emit();
  h.layout_only();
  if (field->has<HasBorder>()) {
    const auto &b = field->get<HasBorder>().border;
    CHECK_APPROX(b.top.thickness.value, 2.f);
    const Color accent = h.context().theme.accent;
    CHECK(b.top.color.r == accent.r && b.top.color.g == accent.g &&
          b.top.color.b == accent.b);
  } else {
    ui_test::check(false, "focused field has a border", __FILE__, __LINE__);
  }
  (void)area;
}

TEST(auto_grow_resolves_line_height_and_padding_at_1080p) {
  auto *res = EntityHelper::get_singleton_cmp<
      window_manager::ProvidesCurrentResolution>();
  ui_test::check(res != nullptr, "resolution singleton exists", __FILE__,
                 __LINE__);
  if (!res)
    return;
  const auto saved = res->current_resolution;
  res->current_resolution = {1920, 1080};
  ImmTestHarness h;
  std::string text = "a\nb";
  UIComponent *field = nullptr;
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text,
              ComponentConfig{}
                  .with_size(ComponentSize{pixels(200), pixels(40)})
                  .with_font(UIComponent::DEFAULT_FONT, WIDGET_FONT)
                  .with_line_height(h720(20))
                  .with_auto_grow());
    field = h.find("text_area_field");
  });
  res->current_resolution = saved;
  ui_test::check(field != nullptr, "the field exists", __FILE__, __LINE__);
  if (field)
    // h720(20) resolves to 30 at 1080p; vertical padding h720(8) to 12.
    CHECK_APPROX(field->rect().height, 72.f);
}

// An unset line height falls back to the theme ratio when one is set, and to
// the fixed 20px when it is not. An explicit with_line_height beats both.
TEST(unset_line_height_theme_ratio) {
  auto *res = EntityHelper::get_singleton_cmp<
      window_manager::ProvidesCurrentResolution>();
  ui_test::check(res != nullptr, "resolution singleton exists", __FILE__,
                 __LINE__);
  if (!res)
    return;
  const auto saved = res->current_resolution;
  res->current_resolution = {1280, 720};
  auto grown_height = [](float ratio, bool explicit_height) {
    ImmTestHarness h;
    std::string text = "a\nb";
    UIComponent *field = nullptr;
    two_frames(h, [&] {
      h.context().theme.text_area_line_height_ratio = ratio;
      auto config = ComponentConfig{}
                        .with_size(ComponentSize{pixels(200), pixels(40)})
                        .with_font(UIComponent::DEFAULT_FONT, WIDGET_FONT)
                        .with_auto_grow();
      if (explicit_height)
        config.with_line_height(pixels(20));
      text_area(h.context(), mk(h.root(), 0), text, config);
      field = h.find("text_area_field");
    });
    return field ? field->rect().height : -1.f;
  };
  // Legacy: 2 rows x 20px + 8px vertical padding.
  CHECK_APPROX(grown_height(0.f, false), 48.f);
  // Ratio: 2 rows x (1.45 x 20px font) + 8px.
  CHECK_APPROX(grown_height(1.45f, false), 66.f);
  // Explicit config wins over the theme ratio.
  CHECK_APPROX(grown_height(1.45f, true), 48.f);
  res->current_resolution = saved;
}

TEST(alt_backspace_deletes_the_word_behind) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  press(h, text, ui_test::TestInputAction::TextDeleteWordBack, 16);
  CHECK(text == "alpha beta ");
}

TEST(alt_delete_deletes_the_word_ahead) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  press(h, text, ui_test::TestInputAction::TextDeleteWordForward, 0);
  CHECK(text == " beta gamma");
}

// Trailing whitespace goes with the word attached to it, in one press --
// deleting only the run of spaces and leaving the word behind is the wrong
// half. Same rule forwards, over leading whitespace.
TEST(alt_backspace_takes_trailing_spaces_and_the_word_together) {
  {
    ImmTestHarness h;
    std::string text = "alpha beta   ";
    press(h, text, ui_test::TestInputAction::TextDeleteWordBack, 13);
    CHECK(text == "alpha ");
  }
  {
    // A single trailing space is the same case, not a special one.
    ImmTestHarness h;
    std::string text = "alpha beta ";
    press(h, text, ui_test::TestInputAction::TextDeleteWordBack, 11);
    CHECK(text == "alpha ");
  }
  {
    ImmTestHarness h;
    std::string text = "   alpha beta";
    press(h, text, ui_test::TestInputAction::TextDeleteWordForward, 0);
    CHECK(text == " beta");
  }
}

// The cursor lands where the deletion started, not adrift in what is left.
TEST(alt_backspace_leaves_the_cursor_at_the_join) {
  ImmTestHarness h;
  std::string text = "alpha beta   ";
  auto *s = press(h, text, ui_test::TestInputAction::TextDeleteWordBack, 13);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s)
    CHECK(s->cursor_position == 6);
}

// Word motion skips the same span it would delete, so Alt+Left then
// Alt+Backspace do not disagree about where the word begins.
TEST(alt_left_skips_trailing_spaces_to_the_word_start) {
  ImmTestHarness h;
  std::string text = "alpha beta   ";
  auto *s = press(h, text, ui_test::TestInputAction::TextWordLeft, 13);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s)
    CHECK(s->cursor_position == 6);
}

// Home/End go to the ends of the VISUAL row. With wrapping on, the source-line
// versions would jump to the far end of the whole paragraph instead.
TEST(home_goes_to_the_start_of_the_wrapped_row) {
  ImmTestHarness h;
  // 200px wide at 10px/char, minus padding -> wraps well before the end.
  std::string text = "aaa bbb ccc ddd eee fff ggg hhh iii jjj kkk lll";
  auto *s = press(h, text, ui_test::TestInputAction::TextHome, 40);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    const size_t row = s->layout_cache.line_at_offset(40);
    ui_test::check(row > 0, "offset 40 is on a wrapped row, not the first",
                   __FILE__, __LINE__);
    CHECK(s->cursor_position == s->layout_cache.line(row).source_offset);
    CHECK(s->cursor_position != 0); // NOT the start of the paragraph
  }
}

TEST(end_goes_to_the_end_of_the_wrapped_row) {
  ImmTestHarness h;
  std::string text = "aaa bbb ccc ddd eee fff ggg hhh iii jjj kkk lll";
  auto *s = press(h, text, ui_test::TestInputAction::TextEnd, 4);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(s->cursor_position == s->layout_cache.line(0).end_offset());
    CHECK(s->cursor_position != text.size()); // NOT the end of the paragraph
  }
}

// ---------------------------------------------------------------------------
// Wheel scrolling
// ---------------------------------------------------------------------------

namespace {
// Put the mouse over the field, turn the wheel, and report the scroll offset.
float scroll_after_wheel(const std::string &content, float box_h, float wheel,
                         int idle_frames = 0, bool blocked = false) {
  ImmTestHarness h;
  std::string text = content;
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, box_h));
    area = &r.ent();
  };
  h.begin_frame();
  emit();
  h.layout_only();
  // Park the cursor at the top so ensure_cursor_visible is not what moves it.
  if (area && area->has<ti::HasTextAreaState>())
    area->get<ti::HasTextAreaState>().cursor_position = 0;

  if (UIComponent *f = h.find("text_area_field")) {
    const RectangleType r = f->rect();
    h.context().mouse.pos =
        Vector2Type{r.x + r.width * 0.5f, r.y + r.height * 0.5f};
  }
  // get_mouse_wheel_move_v only reads the injector in test mode.
  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();
  testing::input_injector::set_mouse_wheel(0.f, wheel);
  if (blocked) h.context().add_input_gate("modal", [](EntityID) { return false; });

  h.begin_frame();
  emit();
  h.layout_only();
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  for (int i = 0; i < idle_frames; ++i) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
  return area && area->has<ti::HasTextAreaState>()
             ? area->get<ti::HasTextAreaState>().scroll_offset_y
             : -1.f;
}
} // namespace

TEST(the_wheel_scrolls_a_field_whose_content_overflows) {
  // Eight rows in a three-row box.
  const float down = scroll_after_wheel("a\nb\nc\nd\ne\nf\ng\nh", 70.f, -1.f);
  CHECK_APPROX(down, LINE_H);
}

TEST(input_gate_blocks_text_area_wheel) {
  CHECK_APPROX(scroll_after_wheel("a\nb\nc\nd\ne\nf\ng\nh", 70.f, -2.f, 0, true), 0.f);
}

TEST(wheel_scrolling_survives_idle_frames) {
  CHECK_APPROX(scroll_after_wheel("a\nb\nc\nd\ne\nf\ng\nh", 70.f, -2.f, 4), 40.f);
}

TEST(fractional_scrolling_aligns_rows_and_caret_and_survives_focus) {
  ImmTestHarness h;
  std::string text = "a\nb\nc\nd\ne\nf\ng\nh";
  Entity *area = nullptr;
  auto emit = [&] {
    area = &text_area(h.context(), mk(h.root(), 0), text,
                      area_config(200.f, 70.f)).ent();
  };
  two_frames(h, emit);
  auto &state = area->get<ti::HasTextAreaState>();
  auto *field = h.find("text_area_field");
  CHECK(field != nullptr);
  if (!field) return;
  h.context().focus_id = field->id;
  state.cursor_position = 0;
  two_frames(h, emit);
  auto *initial_row = h.find("text_area_line");
  auto *initial_caret = h.find("text_area_cursor");
  CHECK(initial_row != nullptr);
  CHECK(initial_caret != nullptr);
  if (!initial_row || !initial_caret) return;
  const float row_y = initial_row->rect().y;
  const float caret_y = initial_caret->rect().y;
  state.scroll_offset_y = 19.f;
  two_frames(h, emit);
  CHECK_APPROX(state.scroll_offset_y, 19.f);
  auto *row = h.find("text_area_line");
  auto *caret = h.find("text_area_cursor");
  CHECK(row != nullptr);
  CHECK(caret != nullptr);
  if (!row || !caret) return;
  auto row_entity = UICollectionHolder::getEntityForID(row->id);
  CHECK(row_entity.valid());
  if (!row_entity.valid()) return;
  const auto row_rect = row_entity.asE().get<HasUIModifiers>().apply_modifier(row->rect());
  CHECK_APPROX(row_rect.y, row_y - 19.f);
  CHECK_APPROX(caret->rect().y, caret_y - 19.f);
  CHECK(count_line_divs() == 5);

  h.context().last_action = ui_test::TestInputAction::TextHome;
  two_frames(h, emit);
  CHECK_APPROX(state.scroll_offset_y, 0.f);
  h.context().last_action = ui_test::TestInputAction::None;
  state.scroll_offset_y = 98.f;
  text = "short";
  two_frames(h, emit);
  CHECK_APPROX(state.scroll_offset_y, 0.f);
}

TEST(the_wheel_does_not_scroll_past_the_top) {
  const float up = scroll_after_wheel("a\nb\nc\nd\ne\nf\ng\nh", 70.f, 1.f);
  CHECK_APPROX(up, 0.f);
}

// The wheel is consume-once, so a field that cannot scroll must leave it for
// whatever scroll view encloses it rather than swallowing it.
TEST(a_field_that_fits_its_content_leaves_the_wheel_alone) {
  const float none = scroll_after_wheel("a\nb", 200.f, -1.f);
  CHECK_APPROX(none, 0.f);
}

// ---------------------------------------------------------------------------
// Selection geometry
//
// These work in SOURCE offsets, not joined_text offsets. A soft break consumes
// the space it broke at, so the two spaces disagree by one byte per wrapped
// row -- which is exactly the drift that would put a highlight a character off
// on every line after the first.
// ---------------------------------------------------------------------------

TEST(a_range_inside_one_row_is_one_rect) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f); // "hello world" | "again"
  auto rects = ti::selection_rects(c, src, 0, 5, Vector2Type{0.f, 0.f}, LINE_H,
                                   measure);
  CHECK(rects.size() == 1);
  if (rects.size() == 1) {
    CHECK_APPROX(rects[0].x, 0.f);
    CHECK_APPROX(rects[0].width, 5.f * CHAR_W);
    CHECK_APPROX(rects[0].height, LINE_H);
  }
}

// A range spanning rows yields one rect per row, first and last partial.
TEST(a_range_across_rows_is_one_rect_per_row) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f);
  auto rects = ti::selection_rects(c, src, 6, 14, Vector2Type{0.f, 0.f},
                                   LINE_H, measure);
  CHECK(rects.size() == 2);
  if (rects.size() == 2) {
    // Row 0: "world" -- from byte 6 to the end of the row.
    CHECK_APPROX(rects[0].x, 6.f * CHAR_W);
    CHECK_APPROX(rects[0].width, 5.f * CHAR_W);
    CHECK_APPROX(rects[0].y, 0.f);
    // Row 1: "ag" -- source offset 12, so the range covers its first 2 bytes.
    CHECK_APPROX(rects[1].x, 0.f);
    CHECK_APPROX(rects[1].width, 2.f * CHAR_W);
    CHECK_APPROX(rects[1].y, LINE_H);
  }
}

TEST(an_empty_range_yields_no_rects) {
  const std::string src = "hello world";
  auto c = layout(src, 20.f);
  CHECK(ti::selection_rects(c, src, 4, 4, Vector2Type{0.f, 0.f}, LINE_H,
                            measure)
            .empty());
}

// The break between rows is not drawn, so selecting only across it paints
// nothing rather than a stray sliver.
TEST(a_range_covering_only_a_break_paints_nothing) {
  const std::string src = "ab\ncd";
  auto c = layout(src, 40.f);
  auto rects = ti::selection_rects(c, src, 2, 3, Vector2Type{0.f, 0.f},
                                   LINE_H, measure);
  CHECK(rects.empty());
}

TEST(origin_offsets_every_rect) {
  const std::string src = "abcd";
  auto c = layout(src, 40.f);
  auto rects = ti::selection_rects(c, src, 0, 2, Vector2Type{7.f, 3.f},
                                   LINE_H, measure);
  CHECK(rects.size() == 1);
  if (rects.size() == 1) {
    CHECK_APPROX(rects[0].x, 7.f);
    CHECK_APPROX(rects[0].y, 3.f);
  }
}

// ---------------------------------------------------------------------------
// point -> offset
// ---------------------------------------------------------------------------

TEST(offset_at_point_finds_the_byte_under_the_cursor) {
  const std::string src = "hello world again";
  auto c = layout(src, 11.f);
  // Row 0, three characters in.
  CHECK(ti::offset_at_point(c, src, Vector2Type{3.f * CHAR_W, 5.f}, LINE_H,
                            measure) == 3);
  // Row 1, two characters in -- source offset 12 + 2, NOT 11 + 2. This is the
  // consumed-space byte that a joined_text mapping would lose.
  CHECK(ti::offset_at_point(c, src, Vector2Type{2.f * CHAR_W, LINE_H + 5.f},
                            LINE_H, measure) == 14);
}

TEST(offset_at_point_clamps_off_the_ends) {
  const std::string src = "ab\ncd";
  auto c = layout(src, 40.f);
  // Above the first row, and left of it.
  CHECK(ti::offset_at_point(c, src, Vector2Type{-99.f, -99.f}, LINE_H,
                            measure) == 0);
  // Below the last row and off its right edge clamps to the end of the text.
  CHECK(ti::offset_at_point(c, src, Vector2Type{999.f, 999.f}, LINE_H,
                            measure) == 5);
}

// ---------------------------------------------------------------------------
// Selection through the widget
// ---------------------------------------------------------------------------

TEST(select_all_selects_the_whole_text) {
  ImmTestHarness h;
  std::string text = "alpha beta";
  auto *s = press(h, text, ui_test::TestInputAction::TextSelectAll, 0);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(s->has_selection());
    CHECK(s->selection_start() == 0);
    CHECK(s->selection_end() == text.size());
    CHECK(s->selected_text() == "alpha beta");
  }
}

// Typing over a selection replaces it -- without this, select-all then type
// appends instead of overwriting.
TEST(readonly_text_area_rejects_backspace_and_word_delete) {
  {
    ImmTestHarness h;
    std::string text = "alpha beta gamma";
    auto *s = press_cfg(h, text, ui_test::TestInputAction::TextBackspace, 5,
                        area_config(200.f, 200.f).with_readonly());
    CHECK(text == "alpha beta gamma");
    ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
    if (s) {
      CHECK(s->readonly);
      CHECK(!s->disabled);
      CHECK(s->is_focused);
    }
  }
  {
    ImmTestHarness h;
    std::string text = "alpha beta gamma";
    press_cfg(h, text, ui_test::TestInputAction::TextDeleteWordBack, 16,
              area_config(200.f, 200.f).with_readonly());
    CHECK(text == "alpha beta gamma");
  }
  {
    ImmTestHarness h;
    std::string text = "alpha beta gamma";
    press_cfg(h, text, ui_test::TestInputAction::TextDelete, 5,
              area_config(200.f, 200.f).with_readonly());
    CHECK(text == "alpha beta gamma");
  }
}

TEST(readonly_text_area_rejects_enter_newline) {
  ImmTestHarness h;
  std::string text = "alpha beta";
  press_cfg(h, text, ui_test::TestInputAction::WidgetPress, 5,
            area_config(200.f, 200.f).with_readonly());
  CHECK(text == "alpha beta");
}

TEST(readonly_text_area_still_selects_all) {
  ImmTestHarness h;
  std::string text = "alpha beta";
  auto *s = press_cfg(h, text, ui_test::TestInputAction::TextSelectAll, 0,
                      area_config(200.f, 200.f).with_readonly());
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(s->has_selection());
    CHECK(s->selection_start() == 0);
    CHECK(s->selection_end() == text.size());
    CHECK(s->selected_text() == "alpha beta");
    CHECK(count_line_divs() >= 1);
  }
}

TEST(disabled_text_area_rejects_edits_and_does_not_focus) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  auto *s = press_cfg(h, text, ui_test::TestInputAction::TextBackspace, 5,
                      area_config(200.f, 200.f).with_disabled(true));
  CHECK(text == "alpha beta gamma");
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(s->disabled);
    CHECK(!s->is_focused);
  }
}

TEST(editable_text_area_still_edits) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  press_cfg(h, text, ui_test::TestInputAction::TextBackspace, 5,
            area_config(200.f, 200.f));
  CHECK(text == "alph beta gamma");
}

TEST(typing_replaces_the_selection) {
  ImmTestHarness h;
  std::string text = "alpha beta";
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, 200.f));
    area = &r.ent();
  };
  h.begin_frame();
  emit();
  h.layout_only();
  if (UIComponent *f = h.find("text_area_field"))
    h.context().focus_id = f->id;
  if (area && area->has<ti::HasTextAreaState>()) {
    auto &s = area->get<ti::HasTextAreaState>();
    s.selection_anchor = 0;
    s.cursor_position = 5; // "alpha" selected
  }
  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();
  testing::test_input::push_char('X');
  h.begin_frame();
  emit();
  h.layout_only();
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  CHECK(text == "X beta");
}

// Backspace with a selection deletes the selection, not one character behind
// the cursor.
TEST(backspace_deletes_the_selection) {
  ImmTestHarness h;
  std::string text = "alpha beta";
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, 200.f));
    area = &r.ent();
  };
  h.begin_frame();
  emit();
  h.layout_only();
  if (UIComponent *f = h.find("text_area_field"))
    h.context().focus_id = f->id;
  if (area && area->has<ti::HasTextAreaState>()) {
    auto &s = area->get<ti::HasTextAreaState>();
    s.selection_anchor = 0;
    s.cursor_position = 6;
  }
  h.context().last_action = ui_test::TestInputAction::TextBackspace;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(text == "beta");
}

// Shift+Left extends rather than collapsing, which is what makes keyboard
// selection possible at all.
TEST(shift_arrow_extends_the_selection) {
  ImmTestHarness h;
  std::string text = "alpha beta";
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(200.f, 200.f));
    area = &r.ent();
  };
  h.begin_frame();
  emit();
  h.layout_only();
  if (UIComponent *f = h.find("text_area_field"))
    h.context().focus_id = f->id;
  if (area && area->has<ti::HasTextAreaState>())
    area->get<ti::HasTextAreaState>().cursor_position = 10;

  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();
  testing::input_injector::set_key_held(keys::LEFT_SHIFT);
  h.context().last_action = ui_test::TestInputAction::WidgetLeft;
  h.begin_frame();
  emit();
  h.layout_only();
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;

  if (area && area->has<ti::HasTextAreaState>()) {
    auto &s = area->get<ti::HasTextAreaState>();
    CHECK(s.has_selection());
    CHECK(s.selected_text() == "a");
  }
}

// ---------------------------------------------------------------------------
// Click-to-position, across frames
//
// The listener is installed with addComponentIfMissing, so the lambda stored
// on the FIRST frame is the one that runs for the life of the widget. Anything
// it closed over from that frame's stack is long gone by the time a real click
// arrives. These run several frames before clicking, which is the only way to
// catch that -- a same-frame click would read the stack while it is still warm
// and pass.
// ---------------------------------------------------------------------------

namespace {
// Build the field over several frames, then click at `local_x` within it.
size_t cursor_after_click_at(const std::string &content, float local_x,
                             int frames_before_click) {
  ImmTestHarness h;
  std::string text = content;
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(400.f, 200.f));
    area = &r.ent();
  };
  for (int i = 0; i < frames_before_click; i++) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
  UIComponent *f = h.find("text_area_field");
  if (!f || !area || !area->has<ti::HasTextAreaState>())
    return static_cast<size_t>(-1);
  h.context().focus_id = f->id;

  const RectangleType fr = f->rect();
  h.context().mouse.pos =
      Vector2Type{fr.x + f->computed_padd[Axis::left] + local_x,
                  fr.y + f->computed_padd[Axis::top] + 5.f};

  // Fire the stored listener, exactly as HandleClicks would.
  Entity *field_ent = nullptr;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "text_area_field")
      field_ent = e.get();
  }
  if (!field_ent || !field_ent->has<HasClickListener>())
    return static_cast<size_t>(-1);
  field_ent->get<HasClickListener>().cb(*field_ent);

  return area->get<ti::HasTextAreaState>().cursor_position;
}
} // namespace

// Clicking five characters in must put the caret at byte 5, not at 0 and not
// at the end.
TEST(clicking_in_the_middle_positions_the_caret) {
  const size_t at = cursor_after_click_at("hello world", 5.f * CHAR_W, 1);
  CHECK(at == 5);
}

// The same click, several frames later. This is the one that fails if the
// listener closed over the frame that installed it.
TEST(clicking_still_positions_the_caret_many_frames_later) {
  const size_t at = cursor_after_click_at("hello world", 5.f * CHAR_W, 5);
  CHECK(at == 5);
}

// Clicking at the left edge is byte 0 -- pins that the test above is measuring
// position and not just "something non-zero happened".
TEST(clicking_at_the_start_gives_offset_zero) {
  const size_t at = cursor_after_click_at("hello world", 0.f, 5);
  CHECK(at == 0);
}

TEST(clicking_past_the_end_of_a_row_clamps_to_its_end) {
  const size_t at = cursor_after_click_at("hello", 999.f, 5);
  CHECK(at == 5);
}

// ---------------------------------------------------------------------------
// Double and triple click
// ---------------------------------------------------------------------------

namespace {
// Click `times` at the same spot, as consecutive clicks within the multi-click
// window. Returns the state so the caller can read the selection.
ti::HasTextAreaState *multi_click(ImmTestHarness &h, std::string &text,
                                  float local_x, int times,
                                  bool drag_after = false) {
  Entity *area = nullptr;
  auto emit = [&] {
    auto r = text_area(h.context(), mk(h.root(), 0), text,
                       area_config(400.f, 200.f));
    area = &r.ent();
  };
  for (int i = 0; i < 3; i++) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
  UIComponent *f = h.find("text_area_field");
  if (!f || !area || !area->has<ti::HasTextAreaState>())
    return nullptr;
  h.context().focus_id = f->id;

  const RectangleType fr = f->rect();
  h.context().mouse.pos =
      Vector2Type{fr.x + f->computed_padd[Axis::left] + local_x,
                  fr.y + f->computed_padd[Axis::top] + 5.f};
  h.context().mouse.left_down = true;
  h.context().mouse.press_moved = false;

  Entity *fe = nullptr;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "text_area_field")
      fe = e.get();
  }
  if (!fe || !fe->has<HasClickListener>())
    return nullptr;

  for (int i = 0; i < times; i++) {
    fe->get<HasClickListener>().cb(*fe);
    // HandleDrags fires on the press as well, so a real click runs both.
    if (fe->has<HasDragListener>())
      fe->get<HasDragListener>().cb(*fe);
  }
  if (drag_after) {
    // A drag is a press that MOVED, so move the pointer as well as the flag.
    h.context().mouse.press_moved = true;
    h.context().mouse.pos.x += 5.f * CHAR_W;
    fe->get<HasDragListener>().cb(*fe);
  }
  h.context().mouse.left_down = false;
  return &area->get<ti::HasTextAreaState>();
}
} // namespace

// Double-clicking inside a word selects the whole word, not the character
// under the pointer and not up to it.
TEST(double_click_in_the_middle_of_a_word_selects_it) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  // Byte 8 is the 't' in "beta", which spans [6, 10).
  auto *s = multi_click(h, text, 8.f * CHAR_W, 2);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(s->has_selection());
    CHECK(s->selection_start() == 6);
    CHECK(s->selection_end() == 10);
    CHECK(s->selected_text() == "beta");
  }
}

// The drag that follows the press must not collapse it. This is the case that
// broke: HandleDrags fires on the press, not only on movement.
TEST(the_press_after_a_double_click_does_not_collapse_the_word) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  auto *s = multi_click(h, text, 8.f * CHAR_W, 2);
  if (s)
    CHECK(s->selected_text() == "beta");
}

// A genuine drag -- pointer actually moved -- still extends, so the guard
// above did not simply disable dragging.
TEST(a_real_drag_still_extends_the_selection) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  auto *s = multi_click(h, text, 3.f * CHAR_W, 1, /*drag_after=*/true);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s)
    CHECK(s->has_selection());
}

TEST(triple_click_selects_the_whole_visual_row) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  auto *s = multi_click(h, text, 8.f * CHAR_W, 3);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(s->selection_start() == 0);
    CHECK(s->selection_end() == text.size());
  }
}

// One click is still one click -- pins that the two above measure the count
// and not "any click selects something".
TEST(a_single_click_selects_nothing) {
  ImmTestHarness h;
  std::string text = "alpha beta gamma";
  auto *s = multi_click(h, text, 8.f * CHAR_W, 1);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(!s->has_selection());
    CHECK(s->cursor_position == 8);
  }
}

// On a wrapped paragraph, triple click takes the visual row it was clicked on,
// not the whole source paragraph.
TEST(triple_click_on_a_wrapped_row_takes_only_that_row) {
  ImmTestHarness h;
  // 400px wide at 10px/byte minus padding -> wraps around 39 bytes.
  std::string text = "aaa bbb ccc ddd eee fff ggg hhh iii jjj kkk lll mmm";
  auto *s = multi_click(h, text, 5.f * CHAR_W, 3);
  ui_test::check(s != nullptr, "state exists", __FILE__, __LINE__);
  if (s) {
    CHECK(s->selection_start() == 0);
    // Strictly inside the text: the row ends before the paragraph does.
    CHECK(s->selection_end() < text.size());
    CHECK(s->selection_end() > 0);
  }
}

TEST(area_selection_and_caret_stay_square_under_rounded_theme) {
  ImmTestHarness h;
  h.context().theme.corner_radius = 12;
  std::string text = "alpha beta gamma";
  Entity *area = nullptr;
  auto emit = [&] {
    auto result = text_area(h.context(), mk(h.root(), 0), text,
        area_config(100, 160).with_corner_radius(12));
    area = &result.ent();
  };
  two_frames(h, emit);
  auto *field = h.find("text_area_field");
  CHECK(field != nullptr);
  if (!field || !area) return;
  h.context().set_focus(field->id);
  auto &state = area->get<ti::HasTextAreaState>();
  state.selection_anchor = 0;
  state.cursor_position = text.size();
  two_frames(h, emit);
  CHECK(state.has_selection());
  CHECK(state.selected_text() == text);
  CHECK(state.layout_cache.line_count() > 1);
  size_t selections = 0;
  size_t cursors = 0;
  for (const auto &node : h.coll.get_entities()) {
    if (!node || !node->has<UIComponentDebug>()) continue;
    const auto name = node->get<UIComponentDebug>().name();
    if (name != "text_area_selection" && name != "text_area_cursor") continue;
    const auto rect = node->get<UIComponent>().rect();
    if (name == "text_area_selection") {
      ++selections;
      CHECK(rect.width > 2);
      CHECK_APPROX(rect.height, LINE_H);
    } else {
      ++cursors;
      CHECK_APPROX(rect.width, 2);
      CHECK(rect.height > 0);
    }
    CHECK(node->has<HasRoundedCorners>());
    if (!node->has<HasRoundedCorners>()) continue;
    const auto &corners = node->get<HasRoundedCorners>();
    CHECK_APPROX(resolve_roundness(corners.radius_px, corners.roundness,
                                   node->get<UIComponent>().rect()), 0);
  }
  CHECK(selections == state.layout_cache.line_count());
  CHECK(cursors == 1);
}

TEST(text_area_wrap_measurement_matches_its_line_labels) {
  const float old_scale = ThemeDefaults::get().theme.ui_scale;
  ThemeDefaults::get().theme.ui_scale = 1.4f;
  for (auto mode : {ScalingMode::Adaptive, ScalingMode::Proportional}) {
    ui_test::ImmTestHarness h;
    h.context().theme.ui_scale = 1.4f;
    h.context().scaling_mode = mode == ScalingMode::Adaptive
                                  ? ScalingMode::Proportional : ScalingMode::Adaptive;
    std::string value = "Tier text";
    for (int frame = 0; frame < 2; ++frame) {
      h.begin_frame();
      auto area = text_area(h.context(), mk(h.root(), 0), value,
          ComponentConfig{}.with_size({pixels(300), pixels(150)})
              .with_font_size(FontSize::Medium).with_scaling_mode(mode));
      h.layout_only();
      const float base = ThemeDefaults::get().theme.font_sizing.get(FontSize::Medium);
      const float expected = base * (mode == ScalingMode::Adaptive ? 1.4f : 600.f / 720.f);
      CHECK_APPROX(area.ent().get<afterhours::text_input::HasTextAreaState>().render_font_size, expected);
      const auto *line = h.find("text_area_line");
      CHECK(line != nullptr);
      if (!line) continue;
      CHECK(line->resolved_scaling_mode == mode);
      CHECK_APPROX(resolve_to_pixels(line->font_size, 600.f, mode, 1.4f), expected);
    }
  }
  ThemeDefaults::get().theme.ui_scale = old_scale;
}

TEST(focusing_the_returned_entity_focuses_the_field) {
  ImmTestHarness h;
  std::string text = "notes";
  EntityID wrapper = -1;
  two_frames(h, [&] {
    wrapper = text_area(h.context(), mk(h.root(), 0), text,
                        area_config(200.f, 200.f)).id();
  });
  UIComponent *field = h.find("text_area_field");
  CHECK(field != nullptr);
  if (!field) return;
  h.context().set_focus(wrapper);
  CHECK(h.context().focus_id == field->id);
}

TEST(down_arrow_stays_in_a_focused_text_area) {
  ImmTestHarness h;
  std::string text = "line one\nline two";
  two_frames(h, [&] {
    text_area(h.context(), mk(h.root(), 0), text, area_config(200.f, 200.f));
  });
  UIComponent *field = h.find("text_area_field");
  CHECK(field != nullptr);
  if (!field) return;
  h.context().theme.arrows_tab = true;
  h.context().set_focus(field->id);
  h.context().last_action = ui_test::TestInputAction::WidgetDown;
  h.context().process_tabbing(field->id);
  CHECK(h.context().has_focus(field->id));
}

TEST(r037_line_rows_stay_inside_field_under_zoom) {
  for (float scale : {1.0f, 1.4f, 2.0f}) {
    for (auto mode : {ScalingMode::Adaptive, ScalingMode::Proportional}) {
      for (float width : {200.f, 300.f, 450.f}) {
        ImmTestHarness h;
        h.context().theme.ui_scale = scale;
        h.context().scaling_mode = mode;
        std::string text = "hi\nbye";
        auto emit = [&] {
          text_area(h.context(), mk(h.root(), 0), text,
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(width), pixels(150)})
                        .with_font(UIComponent::DEFAULT_FONT, WIDGET_FONT)
                        .with_line_height(pixels(LINE_H))
                        .with_scaling_mode(mode));
        };
        for (int i = 0; i < 2; i++) {
          h.begin_frame();
          emit();
          h.layout_only(false, {800, 600}, scale);
        }
        auto *field = h.find("text_area_field");
        CHECK(field != nullptr);
        if (!field) continue;
        const auto fr = field->rect();
        const float expect_h =
            mode == ScalingMode::Adaptive ? LINE_H * scale : LINE_H;
        int rows = 0;
        for (const auto &e :
             UICollectionHolder::get().collection.get_entities()) {
          if (!e || !e->has<UIComponentDebug>() ||
              e->get<UIComponentDebug>().name() != "text_area_line")
            continue;
          ++rows;
          const auto lr = e->get<UIComponent>().rect();
          CHECK(lr.x >= fr.x - 0.5f);
          CHECK(lr.x + lr.width <=
                fr.x + fr.width - field->computed_padd[Axis::right] + 0.5f);
          CHECK_APPROX(lr.height, expect_h);
        }
        CHECK(rows == 2);
      }
    }
  }
}

TEST(r037_line_rows_stay_inside_field_when_scrolled) {
  ImmTestHarness h;
  const float scale = 1.4f;
  h.context().theme.ui_scale = scale;
  h.context().scaling_mode = ScalingMode::Adaptive;
  std::string text = "a\nb\nc\nd\ne\nf";
  Entity *area = nullptr;
  auto emit = [&] {
    area = &text_area(h.context(), mk(h.root(), 0), text,
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(300), pixels(70)})
                          .with_font(UIComponent::DEFAULT_FONT, WIDGET_FONT)
                          .with_line_height(pixels(LINE_H))
                          .with_scaling_mode(ScalingMode::Adaptive))
               .ent();
  };
  for (int i = 0; i < 2; i++) {
    h.begin_frame();
    emit();
    h.layout_only(false, {800, 600}, scale);
  }
  CHECK(area != nullptr);
  if (!area) return;
  auto *field = h.find("text_area_field");
  CHECK(field != nullptr);
  if (!field) return;
  const auto fr = field->rect();
  area->get<ti::HasTextAreaState>().scroll_offset_y = LINE_H * scale;
  for (int i = 0; i < 2; i++) {
    h.begin_frame();
    emit();
    h.layout_only(false, {800, 600}, scale);
  }
  int rows = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponentDebug>() ||
        e->get<UIComponentDebug>().name() != "text_area_line")
      continue;
    ++rows;
    const auto lr = e->get<UIComponent>().rect();
    CHECK(lr.x >= fr.x - 0.5f);
    CHECK(lr.x + lr.width <=
          fr.x + fr.width - field->computed_padd[Axis::right] + 0.5f);
    CHECK_APPROX(lr.height, LINE_H * scale);
  }
  CHECK(rows > 0);
}

int main() { return ui_test::run_registered_tests("text_area"); }
