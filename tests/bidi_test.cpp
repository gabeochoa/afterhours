// bidi_test.cpp
// Mixed-direction text: the implicit UAX #9 rules a line at a time, and the
// paths that have to agree with them.
//
// Most cases measure ten pixels a codepoint, so every x below is arithmetic.
// The renderer cases at the end use the harness stub instead, which charges
// a byte, and assert on what was drawn rather than on widths.
//
// The expected Arabic is presentation forms in visual order, which is what a
// font atlas needs. Pasting one of those literals into an editor that does
// its own bidi will show it reversed again; that's the editor being helpful,
// not the literal being wrong.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/curved_text.h>
#include <afterhours/src/plugins/ui/inline_objects.h>
#include <afterhours/src/plugins/ui/selectable_text.h>
#include <afterhours/src/plugins/ui/text_input/utils.h>
#include <afterhours/src/plugins/ui/text_measure.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace uid = afterhours::ui::detail;
namespace ts = afterhours::ui::text_selection;
namespace ti = afterhours::text_input;

namespace {

float measure(const std::string &s) {
  int n = 0;
  for (unsigned char c : s)
    if ((c & 0xC0) != 0x80)
      n++;
  return static_cast<float>(n) * 10.f;
}
float measure_w(const std::string &s, colors::FontWeight) { return measure(s); }
Vector2Type measure2d(const std::string &s) { return {measure(s), 20.f}; }

std::string visual(std::string_view text,
                   TextDirection direction = TextDirection::Auto) {
  return bidi::visual_text(text, direction);
}

TextSpan span(std::string text, Color color = {255, 255, 255, 255}) {
  TextSpan out;
  out.text = std::move(text);
  out.color = color;
  return out;
}

} // namespace

TEST(classes_cover_the_scripts_the_library_draws) {
  using bidi::Class;
  CHECK(bidi::class_of(U'م') == Class::AL);
  CHECK(bidi::class_of(U'ש') == Class::R);
  CHECK(bidi::class_of(U'١') == Class::AN);  // Arabic-Indic
  CHECK(bidi::class_of(U'۱') == Class::EN);  // extended, and not the same
  CHECK(bidi::class_of(U'5') == Class::EN);
  CHECK(bidi::class_of(U'$') == Class::ET);
  CHECK(bidi::class_of(U'-') == Class::ES);
  CHECK(bidi::class_of(U'/') == Class::CS);
  CHECK(bidi::class_of(0x05B8) == Class::NSM); // Hebrew point
  CHECK(bidi::class_of(0x064E) == Class::NSM); // Arabic fatha
  CHECK(bidi::class_of(0x060C) == Class::CS);  // Arabic comma
  CHECK(bidi::class_of(0x200E) == Class::L);   // the marks are strong
  CHECK(bidi::class_of(0x200F) == Class::R);
  CHECK(bidi::class_of(0x202E) == Class::BN); // overrides aren't interpreted
  CHECK(bidi::class_of(0xFFFC) == Class::ON); // an inline object
}

TEST(the_first_strong_character_picks_the_paragraph) {
  CHECK(bidi::paragraph_direction("123 مرحبا") == TextDirection::RightToLeft);
  CHECK(bidi::paragraph_direction("(hello) مرحبا") ==
        TextDirection::LeftToRight);
  CHECK(bidi::paragraph_direction("123 !?") == TextDirection::LeftToRight);
  CHECK(bidi::paragraph_direction("مرحبا", TextDirection::LeftToRight) ==
        TextDirection::LeftToRight);
  // An override is for the field the app already knows about, so English in
  // it still puts its punctuation at the reading end.
  CHECK(visual("hello!", TextDirection::RightToLeft) == "!hello");
  CHECK(visual("مرحبا!", TextDirection::LeftToRight) == "ﺎﺒﺣﺮﻣ!");
}

TEST(one_arabic_word_no_longer_turns_a_label_around) {
  // The reported case. Word reversal put "tonight" at the left.
  CHECK(visual("Deploy مرحبا بالعالم tonight") ==
        "Deploy ﻢﻟﺎﻌﻟﺎﺑ ﺎﺒﺣﺮﻣ tonight");
  CHECK(visual("مرحبا Deploy الليلة") == "ﺔﻠﻴﻠﻟﺍ Deploy ﺎﺒﺣﺮﻣ");
  CHECK(visual("Really مرحبا؟ yes") == "Really ؟ﺎﺒﺣﺮﻣ yes");
}

TEST(hebrew_reads_the_way_it_was_written) {
  CHECK(visual("שלום") == "םולש");
  CHECK(visual("Say שלום עולם now") == "Say םלוע םולש now");
  CHECK(visual("שלום עולם") == "םלוע םולש");
  // Points ride on their letter instead of reversing away from it.
  const auto line = bidi::order_line("שָׁלוֹם");
  CHECK(line.clusters.size() == 4);
  CHECK(line.clusters.back().logical_begin == 0);
}

TEST(numbers_keep_their_own_order_inside_a_sentence) {
  // No strong character, so nothing reverses. The old shaper reversed these
  // because is_arabic covered the whole block.
  CHECK(visual("١٢٣") == "١٢٣");
  CHECK(visual("123") == "123");
  CHECK(visual("عندي ١٢٣ كتاب") == "ﺏﺎﺘﻛ ١٢٣ ﻱﺪﻨﻋ");
  // W2 makes the number Arabic, W4 keeps its point inside it.
  CHECK(visual("الإصدار 3.14 جاهز") == "ﺰﻫﺎﺟ 3.14 ﺭﺍﺪﺻﻹﺍ");
  CHECK(visual("אבג 123 דהו").find("123") != std::string::npos);
  CHECK(visual("אבג 123 דהו") == "והד 123 גבא");
  // A percent sign isn't part of an Arabic number, so it lands where Arabic
  // readers expect it rather than where English would put it.
  CHECK(visual("اكتمل 50% الآن") == "ﻥﻵﺍ %50 ﻞﻤﺘﻛﺍ");
  CHECK(visual("abc 123 مرحبا") == "abc 123 ﺎﺒﺣﺮﻣ");
}

TEST(paths_parentheticals_and_brackets_survive) {
  CHECK(visual("افتح src/ui/label.h الآن") == "ﻥﻵﺍ src/ui/label.h ﺢﺘﻓﺍ");
  // Brackets around Arabic in an English line stay where English put them.
  CHECK(visual("abc (مرحبا) def") == "abc (ﺎﺒﺣﺮﻣ) def");
  // In an Arabic line they take an odd level, and mirroring is what stops
  // the pair drawing inside out.
  const std::string rtl = visual("مرحبا (2026) الليلة");
  CHECK(rtl == "ﺔﻠﻴﻠﻟﺍ (2026) ﺎﺒﺣﺮﻣ");
  const auto line = bidi::order_line("مرحبا (2026) الليلة");
  int mirrored = 0;
  for (const auto &c : line.clusters)
    if ((c.text == "(" || c.text == ")") && c.right_to_left())
      mirrored++;
  CHECK(mirrored == 2);
  CHECK(visual("مرحبا [v2] الليلة").find("[v2]") != std::string::npos);
}

TEST(shaping_still_joins_and_a_pure_run_still_works) {
  // Hanabi's preview hands shape_arabic one Arabic run at a time and draws
  // what comes back. That contract didn't change.
  CHECK(shape_arabic("سلام") == "ﻡﻼﺳ");
  CHECK(shape_arabic("home") == "home");
  // Lam-alef is one glyph covering two letters, and the cluster says so.
  const auto line = bidi::order_line("سلام");
  CHECK(line.clusters.size() == 3);
  CHECK(line.clusters[1].logical_begin == 2);
  CHECK(line.clusters[1].logical_end == 6);
  // Shaped text measured again is the same text, which is what lets
  // measurement shape without caring who got there first.
  CHECK(shape_arabic_logical(shape_arabic_logical("السلام")) ==
        shape_arabic_logical("السلام"));
  CHECK(measure(shape_arabic_logical("سلام")) == 30.f);
  // Controls ride along without reordering anything.
  CHECK(visual("abc\u202Edef") == "abc\u202Edef");
  // A flag is one cluster, so a click can't land inside it.
  const auto flag = bidi::order_line("a 🇺🇸 b");
  CHECK(flag.clusters.size() == 5);
  CHECK(flag.clusters[2].logical_begin == 2 && flag.clusters[2].logical_end == 10);
}

TEST(wrapping_decides_rows_before_anything_reorders_them) {
  const std::string text = "Deploy مرحبا بالعالم tonight again";
  const auto wide = uid::wrap_text_to_width(text, 180.f, measure);
  CHECK(wide.size() == 3);
  if (wide.size() == 3) {
    CHECK(wide[0] == "Deploy ﺎﺒﺣﺮﻣ");
    CHECK(wide[1] == "ﻢﻟﺎﻌﻟﺎﺑ tonight");
    CHECK(wide[2] == "again");
  }
  // Narrower, the same paragraph takes four rows and no row borrows a word
  // from the next one. Reversing first would wrap a different string.
  const auto narrow = uid::wrap_text_to_width(text, 120.f, measure);
  CHECK(narrow.size() == 4);
  if (narrow.size() == 4) {
    CHECK(narrow[0] == "Deploy ﺎﺒﺣﺮﻣ");
    CHECK(narrow[1] == "ﻢﻟﺎﻌﻟﺎﺑ");
    CHECK(narrow[2] == "tonight");
  }
  // Ranges stay logical for an editor, and reconstruct the source words.
  const auto ranges = uid::wrap_lines(text, 180.f, measure);
  CHECK(ranges.size() == 3);
  if (ranges.size() == 3) {
    CHECK(text.substr(ranges[1].begin, ranges[1].end - ranges[1].begin) ==
          "بالعالم tonight");
    CHECK_APPROX(ranges[1].width, 150.f);
  }
  const auto m = uid::measure_wrapped(text, 180.f, measure2d);
  CHECK(m.line_count == 3);
  CHECK_APPROX(m.width, 150.f);
}

TEST(a_wrapped_row_keeps_its_paragraphs_direction) {
  // The second row starts with a path. On its own it looks English, and
  // that's exactly the row a per-row guess gets backwards.
  const std::string text = "مرحبا بالعالم src/ui/label.h الآن جاهز";
  const auto lines = uid::wrap_text_to_width(text, 200.f, measure);
  CHECK(lines.size() == 3);
  if (lines.size() == 3) {
    CHECK(lines[0] == "ﻢﻟﺎﻌﻟﺎﺑ ﺎﺒﺣﺮﻣ");
    CHECK(lines[1] == "ﻥﻵﺍ src/ui/label.h");
    CHECK(lines[2] == "ﺰﻫﺎﺟ");
  }
  // Hard breaks are separate paragraphs, so the second one gets its own say.
  const auto hard = uid::wrap_text_to_width("مرحبا Deploy\nDeploy مرحبا", 1e9f,
                                            measure);
  CHECK(hard.size() == 2);
  if (hard.size() == 2) {
    CHECK(hard[0] == "Deploy ﺎﺒﺣﺮﻣ");
    CHECK(hard[1] == "Deploy ﺎﺒﺣﺮﻣ");
  }
}

TEST(styled_runs_carry_levels_and_logical_bytes) {
  const std::vector<TextSpan> runs{span("Deploy ", {255, 0, 0, 255}),
                                   span("مرحبا بالعالم", {0, 255, 0, 255}),
                                   span(" tonight", {0, 0, 255, 255})};
  const auto lines = uid::wrap_runs_to_width(runs, 1e9f, measure_w);
  CHECK(lines.size() == 1);
  if (lines.size() != 1 || lines[0].size() != 3) {
    CHECK(lines.size() == 1 && lines[0].size() == 3);
    return;
  }
  const auto &line = lines[0];
  CHECK(line[0].text == "Deploy " && line[0].bidi_level == 0);
  CHECK(line[1].text == "ﻢﻟﺎﻌﻟﺎﺑ ﺎﺒﺣﺮﻣ" && line[1].bidi_level == 1);
  CHECK(line[1].color.g == 255);
  CHECK(line[1].logical_begin == 7 && line[1].logical_end == 32);
  CHECK(line[1].logical() == "مرحبا بالعالم");
  CHECK(line[2].text == " tonight");
  CHECK(line[0].paragraph_direction == TextDirection::LeftToRight);
  // Offsets and the clipboard still talk about the source.
  CHECK(ts::joined_text(lines) == "Deploy مرحبا بالعالم tonight");
  CHECK(ts::substring(lines, ts::Range{7, 17}) == "مرحبا");
  CHECK(ts::visual_line_text(line) == "Deploy ﻢﻟﺎﻌﻟﺎﺑ ﺎﺒﺣﺮﻣ tonight");
}

TEST(an_inline_object_takes_its_side_from_the_sentence) {
  register_inline_object("model:watermelon",
                         InlineObjectEntry{1.5f, "watermelon", {}, {}});
  const auto spans = parse_inline_text("انقر على [model:watermelon] للعودة",
                                       Color{255, 255, 255, 255});
  const auto lines = uid::wrap_runs_to_width(spans, 1e9f, measure_w, 20.f);
  CHECK(lines.size() == 1);
  if (lines.size() != 1)
    return;
  size_t object = lines[0].size();
  for (size_t i = 0; i < lines[0].size(); ++i)
    if (lines[0][i].object)
      object = i;
  CHECK(object > 0 && object < lines[0].size() - 1);
  // The sentence reads right to left, so the last run is its first words and
  // they say which bytes they came from.
  CHECK(lines[0].back().logical_begin == 0);
  CHECK(lines[0][object].logical() == kInlineObjectText);
  // shape_spans is the spelling apps already had, and it agrees.
  const auto shaped = shape_spans(spans);
  CHECK(shaped.size() == lines[0].size());
  CHECK(shaped.back().text == lines[0].back().text);
}

TEST(hit_testing_and_the_caret_read_the_visual_row) {
  const std::string text = "abc שלום def";
  const auto line = bidi::order_line(text);
  CHECK(line.visual_text() == "abc םולש def");
  // The Hebrew occupies x 40..80. Its left edge is the END of the word.
  CHECK(bidi::offset_at_x(line, 41.f, measure) == 12);
  CHECK(bidi::offset_at_x(line, 79.f, measure) == 4);
  CHECK(bidi::offset_at_x(line, 0.f, measure) == 0);
  CHECK(bidi::offset_at_x(line, 500.f, measure) == text.size());
  // A caret sits where the next character will appear, which in Hebrew is
  // the right edge of the letter it precedes.
  CHECK_APPROX(bidi::caret_x(line, 4, measure), 80.f);
  CHECK_APPROX(bidi::caret_x(line, 8, measure), 60.f);
  CHECK_APPROX(bidi::caret_x(line, 12, measure), 80.f); // the space after it
  CHECK_APPROX(bidi::caret_x(line, 0, measure), 0.f);
  // Round trip away from direction boundaries, where there's one answer.
  for (size_t offset : {size_t{0}, size_t{1}, size_t{6}, size_t{8},
                        size_t{10}, size_t{14}, size_t{16}})
    CHECK(bidi::offset_at_x(line, bidi::caret_x(line, offset, measure),
                            measure) == offset ||
          offset == 16);
}

TEST(a_selection_can_cover_two_stretches_of_one_row) {
  const std::string text = "abc שלום def";
  const auto line = bidi::order_line(text);
  // From the middle of the Hebrew to the end: the Hebrew taken sits at the
  // left of its run, the English after it at the right of the row, and the
  // letters between them weren't selected.
  const auto bands = bidi::selection_rects(line, 6, text.size(), {0, 0},
                                           20.f, measure);
  CHECK(bands.size() == 2);
  if (bands.size() == 2) {
    CHECK_APPROX(bands[0].x, 40.f);
    CHECK_APPROX(bands[0].width, 30.f);
    CHECK_APPROX(bands[1].x, 80.f);
    CHECK_APPROX(bands[1].width, 40.f);
  }
  const auto whole = bidi::selection_rects(line, 4, 12, {0, 0}, 20.f, measure);
  CHECK(whole.size() == 1);
  if (whole.size() == 1) {
    CHECK_APPROX(whole[0].x, 40.f);
    CHECK_APPROX(whole[0].width, 40.f);
  }
  CHECK(bidi::selection_rects(line, 5, 5, {0, 0}, 20.f, measure).empty());
}

TEST(selection_over_wrapped_lines_stays_in_source_offsets) {
  const std::string text = "abc שלום def\nghi مرحبا jkl";
  const auto lines =
      uid::wrap_runs_to_width({span(text)}, 1e9f, measure_w);
  CHECK(lines.size() == 2);
  CHECK(ts::joined_text(lines) == text);
  // A point inside the Hebrew on row 0, and a band on row 1.
  CHECK(ts::byte_offset_at(lines, {41.f, 5.f}, 20.f, measure) == 12);
  const auto bands = ts::selection_rects(lines, ts::Range{6, 16}, {0, 0},
                                         20.f, measure);
  CHECK(bands.size() == 2);
  const auto second = ts::selection_rects(lines, ts::Range{17, 20}, {0, 0},
                                          20.f, measure);
  CHECK(second.size() == 1);
  if (second.size() == 1)
    CHECK_APPROX(second[0].y, 20.f);
}

TEST(the_editor_cache_orders_rows_it_wrapped) {
  const std::string text = "مرحبا بالعالم src/ui/label.h الآن جاهز";
  ti::TextLayoutCache cache;
  cache.rebuild(text, 200.f, 20.f,
                [](std::string_view s) { return measure(std::string(s)); });
  CHECK(cache.line_count() == 3);
  if (cache.line_count() != 3)
    return;
  // Same rows the renderer wraps to, and the middle one still knows it's in
  // an Arabic paragraph.
  CHECK(cache.bidi_line(text, 1).visual_text() == "ﻥﻵﺍ src/ui/label.h");
  CHECK(cache.bidi_line(text, 1).direction == TextDirection::RightToLeft);
  // A click at the far left of that row lands at the end of its Arabic, not
  // at the start of the path.
  const size_t at = ti::offset_at_point(cache, text, {1.f, 25.f}, 20.f,
                                        [](std::string_view s) {
                                          return measure(std::string(s));
                                        });
  CHECK(at == cache.line(1).end_offset());
  const auto bands = ti::selection_rects(cache, text, cache.line(1).source_offset,
                                         cache.line(1).end_offset(), {0, 0},
                                         20.f, [](std::string_view s) {
                                           return measure(std::string(s));
                                         });
  CHECK(bands.size() == 1);
  if (bands.size() == 1) {
    CHECK_APPROX(bands[0].y, 20.f);
    CHECK_APPROX(bands[0].width, cache.line(1).width);
  }
}

TEST(up_and_down_keep_the_visual_column) {
  ti::HasTextAreaState state{std::string("abc שלום def\n0123456789ab")};
  const auto m = [](std::string_view s) { return measure(std::string(s)); };
  state.layout_cache.rebuild(state.text(), 0.f, 20.f, m);
  CHECK(state.layout_cache.line_count() == 2);
  // Byte 8 is mid-Hebrew and draws at x 60, so straight down is the byte at
  // x 60 of the next row. A logical prefix width would have said x 80.
  state.cursor_position = 8;
  ti::move_cursor_visual_row(state, 1, m);
  CHECK(state.cursor_position == 23);
  ti::move_cursor_visual_row(state, -1, m);
  CHECK(state.cursor_position == 8);
}

TEST(an_ellipsis_lands_at_the_reading_end) {
  const auto cut =
      uid::ellipsize_runs({span("مرحبا بالعالم اليوم")}, 100.f, measure_w);
  CHECK(cut.size() == 1);
  if (cut.size() != 1)
    return;
  CHECK(cut[0].text == "مرحبا ب..."); // still logical, still truncatable
  const auto lines = uid::wrap_runs_to_width(cut, 1e9f, measure_w);
  CHECK(lines.size() == 1 && !lines[0].empty());
  if (lines.size() == 1 && !lines[0].empty())
    CHECK(lines[0][0].text.rfind("...", 0) == 0);
}

TEST(plain_text_lays_out_exactly_as_it_did) {
  const std::string text = "the quick brown fox jumps over 123 dogs!";
  const auto lines = uid::wrap_text_to_width(text, 150.f, measure);
  const auto ranges = uid::wrap_lines(text, 150.f, measure);
  CHECK(lines.size() == ranges.size());
  for (size_t i = 0; i < std::min(lines.size(), ranges.size()); ++i)
    CHECK(lines[i] ==
          text.substr(ranges[i].begin, ranges[i].end - ranges[i].begin));
  const auto runs = uid::wrap_runs_to_width(
      {span("red ", {255, 0, 0, 255}), span("white")}, 1e9f, measure_w);
  CHECK(runs.size() == 1 && runs[0].size() == 2);
  CHECK(runs[0][0].logical_text.empty());
  CHECK(runs[0][0].logical_begin == 0 && runs[0][1].logical_begin == 4);
}

// --- Both renderers ---------------------------------------------------------

namespace {

std::vector<std::string> drawn_text(ImmTestHarness &h) {
  std::vector<std::string> out;
  for (const auto &c : h.drawn("text"))
    out.push_back(c.text);
  return out;
}

ComponentConfig label_config(std::string text, float w = 700.f,
                             float h = 60.f) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_label(std::move(text))
      .with_font_size(20.f)
      .with_alignment(TextAlignment::Left)
      .with_debug_name("label");
}

} // namespace

TEST(the_label_keeps_the_text_it_was_given) {
  ImmTestHarness h;
  auto result = div(h.context(), mk(h.root(), 0),
                    label_config("Deploy مرحبا بالعالم tonight"));
  CHECK(result.ent().get<HasLabel>().label ==
        "Deploy مرحبا بالعالم tonight");
  h.render();
  const auto drawn = drawn_text(h);
  CHECK(drawn.size() == 1);
  if (drawn.size() == 1)
    CHECK(drawn[0] == "Deploy ﻢﻟﺎﻌﻟﺎﺑ ﺎﺒﺣﺮﻣ tonight");
}

TEST(both_renderers_draw_the_same_mixed_line) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        label_config("Deploy مرحبا بالعالم tonight"));
    if (batched)
      h.render_batched();
    else
      h.render();
    const auto drawn = drawn_text(h);
    fprintf(stderr, "        %s drew %zu run(s)\n",
            batched ? "batched" : "immediate", drawn.size());
    CHECK(!drawn.empty());
    std::string joined;
    for (const auto &d : drawn)
      joined += d;
    CHECK(joined == "Deploy ﻢﻟﺎﻌﻟﺎﺑ ﺎﺒﺣﺮﻣ tonight");
  }
}

TEST(both_renderers_wrap_before_they_reorder) {
  // The harness stub charges ten pixels a byte at this size, and shaped
  // Arabic is three bytes a letter, so the box below is wide in stub terms
  // and narrow in words.
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        label_config("Deploy مرحبا بالعالم tonight again", 330.f, 160.f)
            .with_text_overflow(TextOverflow::Wrap));
    if (batched)
      h.render_batched();
    else
      h.render();
    const auto calls = h.drawn("text");
    CHECK(calls.size() >= 3);
    // Rows as drawn, runs put back in the order they landed on the row. The
    // batched path splits a mixed row into runs and the immediate one draws
    // it as a string, and neither is the claim.
    std::vector<std::pair<float, std::vector<const DrawCall *>>> rows;
    for (const auto &c : calls) {
      if (rows.empty() || rows.back().first != c.rect.y)
        rows.push_back({c.rect.y, {}});
      rows.back().second.push_back(&c);
    }
    std::vector<std::string> text;
    for (auto &[y, runs] : rows) {
      std::sort(runs.begin(), runs.end(),
                [](const DrawCall *a, const DrawCall *b) {
                  return a->rect.x < b->rect.x;
                });
      std::string row;
      for (const DrawCall *c : runs)
        row += c->text;
      text.push_back(row);
    }
    CHECK(text.size() == 3);
    if (text.size() == 3) {
      CHECK(text[0] == "Deploy ﺎﺒﺣﺮﻣ");
      CHECK(text[1] == "ﻢﻟﺎﻌﻟﺎﺑ tonight");
      CHECK(text[2] == "again");
    }
  }
}

TEST(a_styled_label_draws_its_runs_in_visual_order) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(700), pixels(60)})
            .with_styled_label({span("Deploy ", {255, 0, 0, 255}),
                                span("مرحبا", {0, 255, 0, 255}),
                                span(" tonight", {0, 0, 255, 255})})
            .with_font_size(20.f)
            .with_alignment(TextAlignment::Left));
    if (batched)
      h.render_batched();
    else
      h.render();
    const auto calls = h.drawn("text");
    CHECK(calls.size() == 3);
    if (calls.size() != 3)
      continue;
    // Paint order isn't the claim: where they landed is.
    std::vector<const DrawCall *> by_x;
    for (const auto &c : calls)
      by_x.push_back(&c);
    std::sort(by_x.begin(), by_x.end(),
              [](const DrawCall *a, const DrawCall *b) {
                return a->rect.x < b->rect.x;
              });
    CHECK(by_x[0]->text == "Deploy ");
    CHECK(by_x[2]->text == " tonight");
    CHECK(by_x[1]->rect.x > by_x[0]->rect.x);
  }
}

TEST(the_direction_override_reaches_the_renderer) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        label_config("hello!").with_text_direction(TextDirection::RightToLeft));
    if (batched)
      h.render_batched();
    else
      h.render();
    const auto drawn = drawn_text(h);
    CHECK(drawn.size() >= 1);
    std::string joined;
    for (const auto &d : drawn)
      joined += d;
    CHECK(joined == "!hello");
  }
  // And through apply_overrides, which is the list config_size_test guards.
  ComponentConfig base;
  const auto merged = base.apply_overrides(
      ComponentConfig{}.with_text_direction(TextDirection::RightToLeft));
  CHECK(merged.text_direction == TextDirection::RightToLeft);
}

TEST(a_selectable_label_selects_what_it_drew) {
  const std::string text = "abc שלום def";
  ti::TextLayoutCache cache;
  cache.rebuild(text, 1e9f, 20.f,
                [](std::string_view s) { return measure(std::string(s)); });
  const size_t at = selectable_text::offset_at(
      cache, text, {41.f, 5.f}, 20.f, TextAlignment::Left, 400.f,
      [](const std::string &s) { return measure(s); });
  CHECK(at == 12);
  const auto bands = selectable_text::selection_rects(
      cache, text, ts::Range{6, text.size()}, {0, 0}, 20.f,
      TextAlignment::Left, 400.f,
      [](const std::string &s) { return measure(s); });
  CHECK(bands.size() == 2);
}

TEST(curved_text_goes_around_the_arc_in_visual_order) {
  const auto glyphs = layout_text_on_arc(
      "a سلام b", 0.f, 0.f, ArcText{.radius = 100.f},
      [](std::string_view) { return 10.f; });
  CHECK(glyphs.size() == 7);
  if (glyphs.size() == 7) {
    CHECK(glyphs.front().text == "a");
    CHECK(glyphs.back().text == "b");
    // Lam-alef is one glyph whose span covers both letters.
    CHECK(glyphs[3].span.end - glyphs[3].span.begin == 4);
  }
}

int main() { return ui_test::run_registered_tests("bidi"); }
