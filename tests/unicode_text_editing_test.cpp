// Codepoint limits, grapheme editing, Unicode words and CJK/Thai line
// breaks. Widths are arithmetic here -- ten pixels a grapheme -- so a
// break either lands where the rules say or the test shows the line it
// actually made.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
namespace ti = afterhours::text_input;
namespace ts = afterhours::ui::text_selection;

static float ten_a_grapheme(const std::string &s) {
  std::vector<UnitSpan> spans;
  split_graphemes(s, spans);
  float w = 0.f;
  for (const UnitSpan &g : spans)
    if (unicode::codepoint_at(s, g.begin) != 0x200B)
      w += 10.f;
  return w;
}
static std::vector<std::string> wrap(const std::string &s, float width) {
  return ui::detail::wrap_text_to_width(s, width, ten_a_grapheme);
}
static size_t graphemes(const std::string &s) {
  std::vector<UnitSpan> spans;
  split_graphemes(s, spans);
  return spans.size();
}
static ti::HasTextInputState field(const std::string &text, size_t cursor) {
  ti::HasTextInputState s;
  s.storage.insert(0, text);
  s.cursor_position = cursor;
  return s;
}

TEST(graphemes_cover_the_scripts_that_were_missing) {
  // What already worked, so a regression in it is visible here too.
  CHECK(graphemes("🇺🇸") == 1);
  CHECK(graphemes("🇺🇸🇫🇷") == 2);
  CHECK(graphemes("👨‍👩‍👧") == 1);
  CHECK(graphemes("é") == 1);
  CHECK(graphemes("👍🏽") == 1);
  CHECK(graphemes("1️⃣") == 1);
  // Indic vowel signs and conjuncts: the old combining list had no
  // Devanagari in it at all, so these came apart under the caret.
  CHECK(graphemes("कि") == 1);
  CHECK(graphemes("क्ष") == 1);
  CHECK(graphemes("नमस्ते") == 3);
  CHECK(graphemes("தமிழ்") == 3);
  CHECK(graphemes("ಕನ್ನಡ") == 3);
  // Thai, Lao, Khmer coeng, Tibetan, a tag flag, jamo, CRLF.
  CHECK(graphemes("กิ่") == 1);
  CHECK(graphemes("ក្ក") == 1);
    CHECK(graphemes("\U0001F3F4\U000E0067\U000E0062\U000E0065\U000E006E\U000E0067\U000E007F") == 1);
  CHECK(graphemes("각") == 1);
  CHECK(graphemes("각") == 1);
  CHECK(graphemes("a\r\nb") == 3);
  CHECK(graphemes("a\nb") == 3);
  // Controls don't swallow their neighbours.
  CHECK(graphemes("a\x01" "b") == 3);
}

TEST(the_caret_and_delete_move_by_grapheme) {
  const std::string text = "aक्ष🇺🇸किb";
  auto s = field(text, 0);
  std::vector<size_t> stops;
  while (s.cursor_position < text.size()) {
    ti::move_cursor_right(s);
    stops.push_back(s.cursor_position);
  }
  CHECK(stops.size() == 5);
  CHECK(stops.back() == text.size());
  ti::move_cursor_left(s);
  CHECK(s.cursor_position == text.size() - 1);
  CHECK(ti::delete_before_cursor(s)); // कि, whole
  CHECK(s.text() == "aक्ष🇺🇸b");
  CHECK(ti::delete_before_cursor(s)); // the flag, whole
  CHECK(s.text() == "aक्षb");
  s.cursor_position = 1;
  CHECK(ti::delete_at_cursor(s)); // the conjunct, whole
  CHECK(s.text() == "ab");
}

TEST(max_length_counts_codepoints_not_bytes) {
  ti::HasTextInputState s;
  s.max_length = 3;
  // Three Japanese characters are nine bytes. The old byte count took one.
  CHECK(ti::insert_char(s, 0x8A2D)); // 設
  CHECK(ti::insert_char(s, 0x5B9A)); // 定
  CHECK(ti::insert_char(s, 0x753B)); // 画
  CHECK(!ti::insert_char(s, 0x9762));
  CHECK(s.text() == "設定画");
  CHECK(s.text_size() == 9);

  // Paste stops at the same line, and a four-byte emoji is one.
  ti::HasTextInputState p;
  p.max_length = 4;
  ti::insert_pasted_text(p, "a🇺🇸bcdef"); // flag is two codepoints
  CHECK(unicode::codepoint_count(p.text()) == 4);
  CHECK(p.text() == "a🇺🇸b");

  ti::HasTextInputState unlimited;
  unlimited.max_length = 0;
  ti::insert_pasted_text(unlimited, std::string(500, 'x'));
  CHECK(unlimited.text_size() == 500);

  // A newline is a codepoint too; it used to walk past the limit.
  ti::HasTextAreaState area;
  area.max_length = 2;
  CHECK(ti::insert_char(area, 'a'));
  CHECK(ti::insert_newline(area));
  CHECK(!ti::insert_newline(area));
  CHECK(!ti::insert_char(area, 'b'));
  CHECK(area.text() == "a\n");
}

TEST(with_max_length_reaches_both_widgets_and_keeps_host_text) {
  ui_test::ImmTestHarness h;
  std::string text = "設定画面です"; // longer than the limit on purpose
  h.begin_frame();
  auto result = imm::text_input(
      h.context(), mk(h.root(), 0), text,
      ComponentConfig{}.with_size({pixels(220), pixels(40)}).with_max_length(3));
  auto &state = result.ent().get<ti::HasTextInputState>();
  CHECK(state.max_length == 3);
  // The bound string isn't truncated under the host; the field just
  // won't accept more.
  CHECK(state.text() == text);
  state.cursor_position = state.text_size();
  CHECK(!ti::insert_char(state, 'x'));
  CHECK(ti::delete_before_cursor(state));

  std::string area_text;
  h.begin_frame();
  auto area = imm::text_area(
      h.context(), mk(h.root(), 1), area_text,
      ComponentConfig{}.with_size({pixels(220), pixels(100)}).with_max_length(5));
  CHECK(area.ent().get<ti::HasTextAreaState>().max_length == 5);
  // Unset keeps each widget's own default.
  h.begin_frame();
  std::string plain;
  auto plain_r = imm::text_input(h.context(), mk(h.root(), 2), plain,
                                 ComponentConfig{}.with_size({pixels(200), pixels(40)}));
  CHECK(plain_r.ent().get<ti::HasTextInputState>().max_length == 256);
  const auto merged = ComponentConfig{}.with_max_length(9).apply_overrides(
      ComponentConfig{}.with_max_length(0));
  CHECK(merged.max_length.has_value() && *merged.max_length == 0);
}

TEST(alt_arrow_stops_at_ideographs) {
  const std::string text = "設定の画面";
  // Each ideograph is a stop, in both directions.
  std::vector<size_t> ends;
  for (size_t p = 0; p < text.size();) {
    p = ts::find_word_end(text, p);
    ends.push_back(p);
  }
  CHECK(ends.size() == 5); // 設 定 の 画 面
  CHECK(ts::find_word_start(text, text.size()) == text.size() - 3);
  CHECK(ts::select_word_at(text, 4) == std::make_pair(size_t{3}, size_t{6}));

  // Kana runs stay together, Hangul words are words, and a Latin word
  // next to CJK doesn't absorb it.
  const std::string kana = "カタカナとひらがな";
  CHECK(ts::find_word_end(kana, 0) == std::string("カタカナ").size());
  CHECK(ts::find_word_end(kana, std::string("カタカナ").size()) == kana.size());
  const std::string mixed = "deploy設定 tonight";
  CHECK(ts::find_word_end(mixed, 0) == 6);
  CHECK(ts::find_word_end(mixed, 6) == 9);
  CHECK(ts::find_word_start("안녕 하세요", std::string("안녕 하세요").size()) ==
        std::string("안녕 ").size());
}

TEST(words_keep_what_they_are_inside) {
  CHECK(ts::select_word_at("don't stop", 1) == std::make_pair(size_t{0}, size_t{5}));
  CHECK(ts::select_word_at("price 1,000.50 today", 8) ==
        std::make_pair(size_t{6}, size_t{14}));
  CHECK(ts::select_word_at("at 12:30 pm", 4) == std::make_pair(size_t{3}, size_t{8}));
  CHECK(ts::find_word_end("done. Next", 0) == 4); // trailing stop isn't the word
  CHECK(ts::select_word_at("abc123 x", 2) == std::make_pair(size_t{0}, size_t{6}));
  CHECK(ts::select_word_at("café λ", 2).second == std::string("café").size());
  // Devanagari and Arabic are words, marks and all.
  const std::string hindi = "नमस्ते दुनिया";
  CHECK(ts::find_word_end(hindi, 0) == std::string("नमस्ते").size());
  const std::string arabic = "مرحبا بالعالم";
  CHECK(ts::find_word_end(arabic, 0) == std::string("مرحبا").size());
  // Policies still mean what they meant.
  CHECK(ts::select_word_at("alpha_beta", 7, ts::WordPolicy::Identifier) ==
        std::make_pair(size_t{0}, size_t{10}));
  CHECK(ts::select_word_at("src/設定/bar.cpp x", 5, ts::WordPolicy::Path) ==
        std::make_pair(size_t{0}, std::string("src/設定/bar.cpp").size()));
  // A click inside a grapheme selects the grapheme, never a byte of it.
  const std::string flag = "a 🇺🇸 b";
  CHECK(ts::select_word_at(flag, 4) ==
        std::make_pair(size_t{2}, size_t{2} + std::string("🇺🇸").size()));
  CHECK(ts::word_range_at("設定", 1).end == 3);
  // Ideographic space separates words.
  CHECK(ts::find_word_end("設定　画面", 6) == std::string("設定　画").size());
}

TEST(word_units_split_cjk_and_keep_punctuation) {
  std::vector<UnitSpan> words;
  split_words("設定の画面", words);
  CHECK(words.size() == 5);
  split_words("Hello, world!", words);
  CHECK(words.size() == 2);
  CHECK(words[0].end == 6); // the comma rides with Hello
  split_words("a　b", words); // U+3000
  CHECK(words.size() == 2);
  split_words("カタカナ 設定", words);
  CHECK(words.size() == 3);
  split_words("  two   words\tand\nlines ", words);
  CHECK(words.size() == 4);
}

TEST(cjk_wraps_between_characters_with_the_prohibitions) {
  // Five characters a line, no spaces anywhere.
  const auto lines = wrap("これはテストのための文章です", 50.f);
  CHECK(lines.size() >= 3);
  for (const auto &line : lines)
    CHECK(ten_a_grapheme(line) <= 50.f);
  std::string joined;
  for (const auto &line : lines)
    joined += line;
  CHECK(joined == "これはテストのための文章です");

  // Closing punctuation never starts a line: the wrapper pulls the
  // previous character down with it rather than stranding the 。
  const auto punct = wrap("あいうえ。かきくけ", 40.f);
  for (const auto &line : punct) {
    CHECK(!line.starts_with("。"));
    CHECK(!line.starts_with("、"));
  }
  CHECK(punct.size() == 3);
  CHECK(punct[0] == "あいう");
  CHECK(punct[1] == "え。かき");

  // Small kana and the prolonged sound mark don't start one either, and
  // an opening bracket doesn't end one.
  const auto small = wrap("きょうはいい", 20.f);
  for (const auto &line : small)
    CHECK(!line.starts_with("ょ"));
  const auto sound = wrap("コーヒーを飲む", 20.f);
  for (const auto &line : sound)
    CHECK(!line.starts_with("ー"));
  const auto brackets = wrap("彼は「設定」と言った", 40.f);
  for (const auto &line : brackets) {
    CHECK(!line.ends_with("「"));
    CHECK(!line.starts_with("」"));
  }
  // Korean breaks between syllables, Chinese between ideographs.
  CHECK(wrap("안녕하세요세계", 30.f).size() == 3);
  CHECK(wrap("你好世界这是一个测试", 40.f).size() == 3);
}

TEST(thai_and_the_explicit_opportunities) {
  const std::string zwsp = "\xE2\x80\x8B";
  // Thai carries its breaks as zero-width spaces. The wrapper takes them
  // and eats the mark it broke at.
  const std::string thai = "สวัสดี" + zwsp + "ชาวโลก" + zwsp + "วันนี้";
  const auto lines = wrap(thai, 60.f);
  CHECK(lines.size() == 3);
  if (lines.size() == 3) {
    CHECK(lines[0] == "สวัสดี");
    CHECK(lines[1].find(zwsp) == std::string::npos);
  }
  // Without them there's no dictionary to consult, so the emergency
  // wrap still makes progress between graphemes.
  const auto bare = wrap("สวัสดีชาวโลกวันนี้อากาศดี", 40.f);
  CHECK(bare.size() > 2);
  for (const auto &line : bare)
    CHECK(ten_a_grapheme(line) <= 40.f);

  // Hyphens and slashes break after themselves.
  const auto hyph = wrap("well-known thing", 60.f);
  CHECK(hyph.size() >= 2);
  CHECK(hyph[0] == "well-");
  const auto slash = wrap("src/plugins/ui", 50.f);
  CHECK(slash[0] == "src/");
  // NBSP holds "10 km" together even when a break there would fit better.
  const std::string nbsp = "go 10\xC2\xA0km now please";
  for (const auto &line : wrap(nbsp, 70.f))
    CHECK(line.find("10") == std::string::npos ||
          line.find("km") != std::string::npos);
  // The ideographic space is a separator the break consumes.
  const auto ideo = wrap("設定　画面　です", 50.f);
  for (const auto &line : ideo)
    CHECK(!line.starts_with("　"));
}

TEST(ascii_wrapping_did_not_move) {
  CHECK(wrap("aaa bbb ccc", 70.f) ==
        std::vector<std::string>({"aaa bbb", "ccc"}));
  CHECK(wrap("see abcdefghij ok", 50.f) ==
        std::vector<std::string>({"see", "abcde", "fghij", "ok"}));
  CHECK(wrap("    indented", 1000.f)[0] == "    indented");
  CHECK(wrap("trailing   ", 1000.f)[0] == "trailing   ");
  CHECK(wrap("a\n\nb", 1000.f).size() == 3);
  // A line of nothing but spaces still covers its source bytes.
  const auto spaces = ui::detail::wrap_lines("          ", 30.f, ten_a_grapheme);
  CHECK(!spaces.empty());
  CHECK(spaces.back().end == 10);
  // Editor ranges: a soft CJK break consumes nothing, so the ranges tile.
  const auto ranges = ui::detail::wrap_lines("設定の画面です", 30.f, ten_a_grapheme);
  CHECK(ranges.size() == 3);
  if (ranges.size() == 3) {
    CHECK(ranges[0].end == ranges[1].begin);
    CHECK(ranges.back().end == std::string("設定の画面です").size());
  }
}

TEST(contains_cjk_means_cjk) {
  CHECK(ti::contains_cjk("設定"));
  CHECK(ti::contains_cjk("aカb"));
  CHECK(!ti::contains_cjk("नमस्ते"));
  CHECK(!ti::contains_cjk("مرحبا"));
  CHECK(!ti::contains_cjk("plain"));
}

int main() { return ui_test::run_registered_tests("unicode text editing"); }
