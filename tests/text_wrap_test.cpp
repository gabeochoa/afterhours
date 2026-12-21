// text_wrap_test.cpp
// Regression tests for word-wrap of static labels (TextOverflow::Wrap).
//
// Build (from the afterhours repo root):
//   clang++ -std=c++23 -I.. -Ivendor examples/text_wrap_test.cpp -o /tmp/t && /tmp/t
//
// Exercises the greedy word-wrap helper used by both render paths
// (RenderImm and RenderBatched) in rendering.h. Uses a deterministic measure
// function (width = chars * 10) so the expected line breaks are exact.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/rendering.h>
#include <afterhours/src/plugins/ui/text_measure.h>

using afterhours::ui::detail::measure_wrapped;
using afterhours::ui::detail::wrap_lines;
using afterhours::ui::detail::wrap_text_to_width;

// Fixed-width measure: every character is 10px wide.
static auto measure10 = [](const std::string &s) {
  return static_cast<float>(s.size()) * 10.f;
};

// 2D variant: width = chars * 10, height = 20 per line.
static auto measure10x20 = [](const std::string &s) {
  return Vector2Type{static_cast<float>(s.size()) * 10.f, 20.f};
};

// Text that fits stays on one line.
TEST(wrap_fits_single_line) {
  auto lines = wrap_text_to_width("hello world", 1000.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0] == "hello world");
}

// Text longer than the width breaks on spaces (greedy).
TEST(wrap_breaks_on_word_boundary) {
  // "aaa bbb ccc" = 11 chars = 110px. Width 70 fits "aaa bbb" (7 -> 70) but
  // not "aaa bbb ccc", so it breaks before "ccc".
  auto lines = wrap_text_to_width("aaa bbb ccc", 70.f, measure10);
  CHECK(lines.size() == 2);
  CHECK(lines[0] == "aaa bbb");
  CHECK(lines[1] == "ccc");
}

// Each word goes on its own line when the width only fits one word.
TEST(wrap_one_word_per_line) {
  auto lines = wrap_text_to_width("one two three", 50.f, measure10);
  CHECK(lines.size() == 3);
  CHECK(lines[0] == "one");
  CHECK(lines[1] == "two");
  CHECK(lines[2] == "three");
}

TEST(wrap_long_word_breaks_between_characters) {
  auto lines = wrap_text_to_width("supercalifragilistic", 50.f, measure10);
  CHECK(lines.size() == 4);
  CHECK(lines[0] == "super");
  CHECK(lines[3] == "istic");
}

TEST(wrap_long_word_after_short_words_starts_its_own_line) {
  auto lines = wrap_text_to_width("see abcdefghij ok", 50.f, measure10);
  CHECK(lines.size() == 4);
  CHECK(lines[0] == "see");
  CHECK(lines[1] == "abcde");
  CHECK(lines[2] == "fghij");
  CHECK(lines[3] == "ok");
}

TEST(wrap_long_word_never_splits_a_grapheme) {
  const std::string flag = "\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8";
  auto lines = wrap_text_to_width("ab" + flag + "cd", 30.f, [](const std::string &s) {
    return 10.f * static_cast<float>(s.size() > 4 ? s.size() / 4 + 1 : s.size());
  });
  for (const auto &line : lines)
    CHECK(line.find("\xF0\x9F\x87\xBA") == std::string::npos ||
          line.find(flag) != std::string::npos);
}

TEST(wrap_glyph_wider_than_the_width_still_makes_progress) {
  auto lines = wrap_text_to_width("abc", 5.f, measure10);
  CHECK(lines.size() == 3);
  CHECK(lines[2] == "c");
}

// Empty text yields a single empty line (never zero lines).
TEST(wrap_empty_text) {
  auto lines = wrap_text_to_width("", 100.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0].empty());
}

// Non-positive width degrades gracefully to a single line.
TEST(wrap_zero_width) {
  auto lines = wrap_text_to_width("a b c", 0.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0] == "a b c");
}

// A realistic sentence wraps into the expected number of lines for a fixed box.
TEST(wrap_sentence_multiple_lines) {
  // 250px wide box. "Configure vibration, save data, and autosave settings."
  auto lines = wrap_text_to_width(
      "Configure vibration, save data, and autosave settings.", 250.f,
      measure10);
  CHECK(lines.size() >= 2); // does not fit on one line
  // No line exceeds the width.
  for (const auto &ln : lines)
    CHECK(measure10(ln) <= 250.f);
}

// Hard newlines always break a line, even when the text would otherwise fit.
TEST(wrap_hard_newline_breaks) {
  auto lines = wrap_text_to_width("alpha\nbeta", 1000.f, measure10);
  CHECK(lines.size() == 2);
  CHECK(lines[0] == "alpha");
  CHECK(lines[1] == "beta");
}

// A blank line between two hard newlines is preserved.
TEST(wrap_blank_line_preserved) {
  auto lines = wrap_text_to_width("a\n\nb", 1000.f, measure10);
  CHECK(lines.size() == 3);
  CHECK(lines[0] == "a");
  CHECK(lines[1].empty());
  CHECK(lines[2] == "b");
}

// Hard newlines and greedy word-wrap combine: each segment wraps independently.
TEST(wrap_newline_plus_wordwrap) {
  // "aaa bbb ccc" wraps to 2 lines at width 70; the "\nddd" forces a 3rd.
  auto lines = wrap_text_to_width("aaa bbb ccc\nddd", 70.f, measure10);
  CHECK(lines.size() == 3);
  CHECK(lines[0] == "aaa bbb");
  CHECK(lines[1] == "ccc");
  CHECK(lines[2] == "ddd");
}

// Leading whitespace is indentation, not padding to be tidied away. Code and
// diff views put text through here, and collapsing runs of spaces silently
// reindents them.
TEST(wrap_preserves_leading_indentation) {
  auto lines = wrap_text_to_width("    indented", 1000.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0] == "    indented");
}

// Runs of spaces inside a line are kept verbatim, so column alignment holds.
TEST(wrap_preserves_runs_of_spaces) {
  auto lines = wrap_text_to_width("a    b", 1000.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0] == "a    b");
}

// Indentation after a hard break survives too -- every line of a code block
// past the first depends on this.
TEST(wrap_preserves_indentation_after_a_hard_break) {
  auto lines = wrap_text_to_width("fn main() {\n    body();\n}", 1000.f,
                                  measure10);
  CHECK(lines.size() == 3);
  if (lines.size() != 3)
    return;
  CHECK(lines[1] == "    body();");
}

// Trailing spaces are kept, so hard-broken text round-trips byte for byte
// (text_selection's offsets index into exactly this text).
TEST(wrap_preserves_trailing_spaces) {
  auto lines = wrap_text_to_width("trailing   ", 1000.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0] == "trailing   ");
}

// The space a soft wrap breaks at IS consumed -- a wrapped line must not start
// with the separator it broke on.
TEST(wrap_consumes_whitespace_at_the_break) {
  // "aaa bbb ccc" at width 70 breaks before "ccc".
  auto lines = wrap_text_to_width("aaa bbb ccc", 70.f, measure10);
  CHECK(lines.size() == 2);
  if (lines.size() != 2)
    return;
  CHECK(lines[1] == "ccc"); // not " ccc"
}

// measure_wrapped reports width (widest line), height (lines * line height),
// and line count.
TEST(measure_wrapped_metrics) {
  auto m = measure_wrapped("one two three", 50.f, measure10x20);
  CHECK(m.line_count == 3);       // one / two / three
  CHECK(m.height == 60.f);        // 3 lines * 20px
  CHECK(m.width == 50.f);         // "three" = 5 chars * 10
}

// measure_wrapped counts blank lines from hard newlines in the height.
TEST(measure_wrapped_counts_blank_lines) {
  auto m = measure_wrapped("a\n\nb", 1000.f, measure10x20);
  CHECK(m.line_count == 3);
  CHECK(m.height == 60.f);        // blank middle line still occupies height
}

// ---------------------------------------------------------------------------
// The public measuring API. Same wrapping as the detail:: helpers, but taking a
// font name and size instead of a callable the caller has to build out of
// FontManager. This is the thing apps were hand-rolling around.
//
// The harness installs a TextMeasureCache stub sized chars * font_size * 0.5,
// so at font_size 20 each char is 10px wide and a line is 20px tall -- the same
// numbers as measure10x20 above, which is what makes the two comparable.
// ---------------------------------------------------------------------------
TEST(public_wrap_text_matches_the_detail_helper) {
  ui_test::ImmTestHarness h;
  const std::string text = "the quick brown fox jumps";

  auto want = wrap_text_to_width(text, 100.f, measure10);
  auto got = afterhours::ui::wrap_text(text, 100.f, "__default", 20.f);

  ui_test::check(got.size() == want.size(), "same line count", __FILE__,
                 __LINE__);
  if (got.size() != want.size()) {
    fprintf(stderr, "        got=%zu want=%zu\n", got.size(), want.size());
    return;
  }
  for (size_t i = 0; i < got.size(); i++)
    ui_test::check(got[i] == want[i], "same line text", __FILE__, __LINE__);
}

TEST(public_measure_text_wrapped_matches_the_detail_helper) {
  ui_test::ImmTestHarness h;
  const std::string text = "the quick brown fox jumps over the lazy dog";

  auto want = measure_wrapped(text, 100.f, measure10x20);
  auto got = afterhours::ui::measure_text_wrapped(text, 100.f, "__default",
                                                  20.f);

  ui_test::check(got.line_count == want.line_count, "same line count",
                 __FILE__, __LINE__);
  CHECK_APPROX(got.width, want.width);
  CHECK_APPROX(got.height, want.height);
}

// The height answer is the whole point -- apps were estimating it.
TEST(public_measure_text_wrapped_reports_a_real_height) {
  ui_test::ImmTestHarness h;
  // 100px wide at 10px/char fits ten characters, so this needs several lines.
  auto m = afterhours::ui::measure_text_wrapped(
      "aaa bbb ccc ddd eee fff", 100.f, "__default", 20.f);
  ui_test::check(m.line_count > 1, "wrapped onto multiple lines", __FILE__,
                 __LINE__);
  CHECK_APPROX(m.height, static_cast<float>(m.line_count) * 20.f);
  ui_test::check(m.width <= 100.f, "no line exceeds the wrap width", __FILE__,
                 __LINE__);
}

// ---------------------------------------------------------------------------
// Font weight resolution. Asking for a weight with no registered variant falls
// back to the base font -- documented and intended -- but it used to do so in
// silence, which is how "no font weight support" gets filed against a library
// that has it.
// ---------------------------------------------------------------------------
TEST(font_weight_resolves_to_a_registered_variant) {
  afterhours::ui::FontManager fm;
  fm.fonts["Inter"] = afterhours::Font{};
  fm.fonts["Inter@bold"] = afterhours::Font{};

  ui_test::check(fm.resolve_weighted("Inter", afterhours::colors::FontWeight::Bold) ==
                     "Inter@bold",
                 "bold resolves to the registered variant", __FILE__,
                 __LINE__);
  ui_test::check(fm.resolve_weighted("Inter", afterhours::colors::FontWeight::Regular) ==
                     "Inter",
                 "regular is the base font", __FILE__, __LINE__);
}

TEST(font_weight_without_a_variant_falls_back_to_the_base) {
  afterhours::ui::FontManager fm;
  fm.fonts["Inter"] = afterhours::Font{};

  ui_test::check(fm.resolve_weighted("Inter", afterhours::colors::FontWeight::SemiBold) ==
                     "Inter",
                 "falls back rather than returning a missing name", __FILE__,
                 __LINE__);
}

TEST(wrap_lines_ranges_reconstruct_the_wrapped_lines) {
  const std::string cases[] = {
      "aaa bbb ccc",  "one two three",   "  indented words here",
      "a    b    c",  "trailing   ",     "aaa bbb ccc\nddd eee",
      "a\n\nb",       "\n",              "x  \n  y z w",
  };
  for (const std::string &text : cases) {
    const auto want = wrap_text_to_width(text, 50.f, measure10);
    const auto got = wrap_lines(text, 50.f, measure10);
    CHECK(got.size() == want.size());
    if (got.size() != want.size())
      continue;
    for (size_t i = 0; i < got.size(); i++) {
      CHECK(text.substr(got[i].begin, got[i].end - got[i].begin) == want[i]);
      CHECK(got[i].width == measure10(want[i]));
    }
  }
}

TEST(wrap_lines_soft_break_skips_the_consumed_spaces) {
  const auto lines = wrap_lines("aaa   bbb", 50.f, measure10);
  CHECK(lines.size() == 2);
  CHECK(lines[0].begin == 0 && lines[0].end == 3);
  CHECK(lines[1].begin == 6 && lines[1].end == 9);
  CHECK(lines[0].width == 30.f && lines[1].width == 30.f);
}

TEST(wrap_lines_utf8_offsets_are_byte_offsets) {
  const std::string text = "\xC3\xA9t\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC "
                           "\xF0\x9F\x98\x80";
  const auto lines = wrap_lines(text, 60.f, measure10);
  CHECK(lines.size() == 3);
  CHECK(text.substr(lines[0].begin, lines[0].end - lines[0].begin) ==
        "\xC3\xA9t\xC3\xA9");
  CHECK(lines[1].begin == 6 && lines[1].end == 12);
  CHECK(lines[2].begin == 13 && lines[2].end == text.size());
}

TEST(wrap_lines_long_word_breaks_into_source_ranges) {
  const auto lines = wrap_lines("ab supercalifragilistic cd", 50.f, measure10);
  CHECK(lines.size() == 6);
  CHECK(lines[1].begin == 3 && lines[1].end == 8);
  CHECK(lines[1].width == 50.f);
  CHECK(lines[4].begin == 18 && lines[4].end == 23);
  CHECK(lines[5].begin == 24 && lines[5].end == 26);
}

TEST(wrap_lines_empty_text_is_one_empty_line) {
  const auto lines = wrap_lines("", 100.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0].begin == 0 && lines[0].end == 0 && lines[0].width == 0.f);
}

TEST(wrap_lines_hard_newlines_split_and_are_not_in_any_range) {
  const std::string text = "alpha\n\nbeta";
  const auto lines = wrap_lines(text, 1000.f, measure10);
  CHECK(lines.size() == 3);
  CHECK(lines[0].begin == 0 && lines[0].end == 5);
  CHECK(lines[1].begin == 6 && lines[1].end == 6);
  CHECK(lines[2].begin == 7 && lines[2].end == 11);
}

TEST(wrap_lines_non_positive_width_is_one_line) {
  const auto lines = wrap_lines("a b\nc", 0.f, measure10);
  CHECK(lines.size() == 1);
  CHECK(lines[0].begin == 0 && lines[0].end == 5);
}

TEST(wrap_runs_empty_run_does_not_split_a_weight_stretch) {
  using afterhours::colors::FontWeight;
  const std::vector<afterhours::ui::TextSpan> runs{
      {"bb", afterhours::Color{}, FontWeight::Bold},
      {"", afterhours::Color{}, FontWeight::Regular},
      {"a qq", afterhours::Color{}, FontWeight::Bold}};
  int calls = 0;
  int regular_calls = 0;
  const auto lines = afterhours::ui::detail::wrap_runs_to_width(
      runs, 1000.f, [&](const std::string &s, FontWeight w) {
        calls++;
        if (w == FontWeight::Regular)
          regular_calls++;
        return static_cast<float>(s.size()) * 10.f;
      });
  CHECK(lines.size() == 1);
  CHECK(calls == 1);
  CHECK(regular_calls == 0);
}

TEST(public_wrap_text_lines_matches_the_detail_helper) {
  ui_test::ImmTestHarness h;
  const std::string text = "the quick brown fox jumps";
  const auto want = wrap_lines(text, 100.f, measure10);
  const auto got = afterhours::ui::wrap_text_lines(text, 100.f, "__default", 20.f);
  CHECK(got.size() == want.size());
  for (size_t i = 0; i < std::min(got.size(), want.size()); i++)
    CHECK(got[i].begin == want[i].begin && got[i].end == want[i].end &&
          got[i].width == want[i].width);
}

// ---------------------------------------------------------------------------
// hanabi #135: counting the lines, and finding a break without measuring the
// growing prefix at every word.
//
// The reference is the word-by-word implementation this replaced, kept
// verbatim. A count that is merely plausible clips a message, so the
// property is agreement with it line for line, not a dozen cases that look
// right.
// ---------------------------------------------------------------------------
namespace {
template <typename MeasureRangeFn>
static inline std::vector<afterhours::ui::detail::WrappedLine>
wrap_ranges_word_by_word(const std::string &text, float max_width,
            MeasureRangeFn &&measure_range) {
  std::vector<afterhours::ui::detail::WrappedLine> lines;
  size_t source_begin = 0;
  while (true) {
    const size_t nl = text.find('\n', source_begin);
    const size_t source_end = nl == std::string::npos ? text.size() : nl;
    if (measure_range(source_begin, source_end) <= max_width) {
      lines.push_back({source_begin, source_end});
      if (nl == std::string::npos)
        return lines;
      source_begin = nl + 1;
      continue;
    }
    size_t begin = source_begin;
    size_t end = source_begin;
    size_t i = source_begin;
    while (i < source_end) {
      size_t word = i;
      while (word < source_end && text[word] == ' ')
        word++;
      if (word == source_end)
        break;
      size_t word_end = word;
      while (word_end < source_end && text[word_end] != ' ')
        word_end++;
      if (end > begin && measure_range(begin, word_end) > max_width) {
        lines.push_back({begin, end});
        begin = word;
      }
      if ((end <= begin || begin == word) &&
          measure_range(begin, word_end) > max_width) {
        const size_t base = begin;
        std::vector<afterhours::ui::UnitSpan> graphemes;
        afterhours::ui::split_graphemes(std::string_view(text).substr(base, word_end - base),
                        graphemes);
        size_t first = 0;
        while (measure_range(base + graphemes[first].begin, word_end) >
               max_width) {
          size_t lo = first + 1;
          size_t hi = graphemes.size();
          while (lo < hi) {
            const size_t mid = lo + (hi - lo + 1) / 2;
            if (measure_range(base + graphemes[first].begin,
                              base + graphemes[mid - 1].end) <= max_width)
              lo = mid;
            else
              hi = mid - 1;
          }
          if (lo == graphemes.size())
            break;
          lines.push_back({base + graphemes[first].begin,
                           base + graphemes[lo - 1].end});
          first = lo;
        }
        begin = base + graphemes[first].begin;
      }
      end = word_end;
      i = word_end;
    }
    lines.push_back({begin, source_end});
    if (nl == std::string::npos)
      return lines;
    source_begin = nl + 1;
  }
}


float proportional(const std::string &s) {
  float width = 0.f;
  for (size_t i = 0; i < s.size(); i++) {
    const char c = s[i];
    width += c == ' '    ? 4.f
             : c == 'i' || c == 'l' || c == '.' || c == ',' ? 3.f
             : c == 'm' || c == 'w' || c == 'A' || c == 'V' ? 13.f
                                                            : 8.f;
    if (i > 0)
      width += 1.f; // spacing lives between characters
    // Kerning at the join, which is why a candidate is measured whole and
    // never as a delta added to the last width.
    if (i > 0 && ((s[i - 1] == 'A' && c == 'V') ||
                  (s[i - 1] == 'T' && c == 'o') ||
                  (s[i - 1] == 'y' && c == 'e')))
      width -= 3.f;
  }
  return width;
}

float per_codepoint(const std::string &s) {
  size_t points = 0;
  for (unsigned char c : s)
    if ((c & 0xC0) != 0x80)
      points++;
  return points == 0 ? 0.f : static_cast<float>(points) * 12.f +
                                   static_cast<float>(points - 1) * 2.f;
}
} // namespace

TEST(galloping_wrap_agrees_with_the_word_by_word_walk) {
  const std::string corpus[] = {
      "the quick brown fox jumps over the lazy dog and then keeps going "
      "for a while longer than one line could possibly hold",
      "  indented words here and more words after them to wrap around",
      "a    b    c     d e      f",
      "trailing spaces have width   ",
      "                    ",
      "x",
      "alpha\n\nbeta gamma delta epsilon zeta eta theta",
      "see abcdefghij ok then supercalifragilisticexpialidocious done",
      "AVAILABLE Total yield AV To ye AVAILABLE Total yield",
      "one\ttwo three\tfour five six seven",
      "\xC3\xA9t\xC3\xA9 \xE6\x97\xa5\xE6\x9C\xAC\xE8\xAA\x9E \xF0\x9F\x98\x80 smile "
      "cafe\xCC\x81 combining marks " "e\xCC\x81" "e\xCC\x81" "e\xCC\x81" "e\xCC\x81",
      "a b c d e f g h i j k l m n o p q r s t u v w x y z",
      "word " "word " "word " "word " "word " "word " "word " "word "
      "word " "word " "word " "word " "word " "word " "word " "word",
      "no-spaces-at-all-in-this-one-just-a-long-hyphenated-thing-to-break",
  };
  const std::function<float(const std::string &)> metrics[] = {
      measure10, proportional, per_codepoint};
  int cases = 0;
  int disagreements = 0;
  for (const auto &metric : metrics)
    for (const std::string &text : corpus)
      for (float width = 5.f; width <= 600.f; width += 7.5f) {
        cases++;
        const auto range = [&](size_t begin, size_t end) {
          return metric(text.substr(begin, end - begin));
        };
        const auto want = wrap_ranges_word_by_word(text, width, range);
        const auto got =
            afterhours::ui::detail::wrap_ranges(text, width, range);
        const std::size_t count =
            afterhours::ui::detail::wrapped_line_count(text, width, metric);
        bool same = got.size() == want.size() && count == want.size();
        for (size_t i = 0; same && i < want.size(); i++)
          same = got[i].begin == want[i].begin && got[i].end == want[i].end;
        if (!same) {
          if (disagreements < 3)
            fprintf(stderr,
                    "        width %.1f: %zu lines against %zu, count %zu, "
                    "text \"%s\"\n",
                    width, got.size(), want.size(), count, text.c_str());
          disagreements++;
        }
      }
  CHECK(cases > 3000);
  CHECK(disagreements == 0);
}

// The count a walk cannot pass: measures, and the bytes handed to them.
TEST(wrapped_line_count_measures_far_less_than_a_walk) {
  std::string text;
  for (int i = 0; i < 400; i++)
    text += i ? " word" : "word";
  size_t calls = 0;
  size_t bytes = 0;
  const auto counted = [&](const std::string &s) {
    calls++;
    bytes += s.size();
    return measure10(s);
  };
  const std::size_t lines =
      afterhours::ui::detail::wrapped_line_count(text, 1000.f, counted);
  const size_t fast_calls = calls;
  const size_t fast_bytes = bytes;

  calls = 0;
  bytes = 0;
  const auto want = wrap_ranges_word_by_word(
      text, 1000.f, [&](size_t begin, size_t end) {
        return counted(text.substr(begin, end - begin));
      });
  CHECK(lines == want.size());
  CHECK(lines == 20);
  printf("        400 words: %zu measures / %zu bytes against %zu / %zu\n",
         fast_calls, fast_bytes, calls, bytes);
  CHECK(fast_calls * 2 < calls);
  CHECK(fast_bytes * 2 < bytes);

  // And on words of uneven length, where the guess is only a guess.
  std::string prose;
  const char *vocabulary[] = {"a", "transcript", "of", "messages",
                              "wrapping", "in", "a", "column", "whose",
                              "width", "changed", "under", "it"};
  for (int i = 0; i < 400; i++) {
    if (i)
      prose += ' ';
    prose += vocabulary[(i * 7 + i / 13) % 13];
  }
  calls = 0;
  bytes = 0;
  const std::size_t prose_lines =
      afterhours::ui::detail::wrapped_line_count(prose, 700.f, counted);
  const size_t prose_calls = calls;
  const size_t prose_bytes = bytes;
  calls = 0;
  bytes = 0;
  const auto prose_want = wrap_ranges_word_by_word(
      prose, 700.f, [&](size_t begin, size_t end) {
        return counted(prose.substr(begin, end - begin));
      });
  CHECK(prose_lines == prose_want.size());
  printf("        uneven: %zu measures / %zu bytes against %zu / %zu\n",
         prose_calls, prose_bytes, calls, bytes);
  CHECK(prose_calls * 2 < calls);
  CHECK(prose_bytes < bytes);

  // A source line that fits is one probe however many words it has.
  calls = 0;
  CHECK(afterhours::ui::detail::wrapped_line_count(text, 100000.f, counted) ==
        1);
  CHECK(calls == 1);
  CHECK(afterhours::ui::detail::wrapped_line_count("", 100.f, measure10) == 1);
  CHECK(afterhours::ui::detail::wrapped_line_count("a b\nc", 0.f, measure10) ==
        1);
}

TEST(public_wrapped_line_count_matches_wrap_text) {
  ui_test::ImmTestHarness h;
  const std::string text =
      "the quick brown fox jumps over the lazy dog\nand again, at length, "
      "until the box has to grow";
  for (float width : {60.f, 100.f, 173.f, 1000.f})
    CHECK(afterhours::ui::wrapped_line_count(text, width, "__default", 20.f) ==
          afterhours::ui::wrap_text(text, width, "__default", 20.f).size());
}

int main() { return ui_test::run_registered_tests("text wrap tests"); }
