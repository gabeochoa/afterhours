
#include "ui_test_harness.h"

#include <afterhours/src/core/text_cache.h>
#include <afterhours/src/plugins/ui/rendering.h>
#include <afterhours/src/plugins/ui/text_measure.h>

using namespace afterhours;
using namespace afterhours::ui;

static auto measure10 = [](const std::string &s) {
  return static_cast<float>(s.size()) * 10.f;
};

TEST(typed_wrap_key_separates_previously_colliding_widths_and_sizes) {
  namespace wm = afterhours::ui::detail::wrap_memo;
  const std::vector<TextSpan> runs{{"hello world", Color{1, 2, 3, 255}}};
  const auto base = wm::key_for(runs, 100.f, 20.f, 1.f, "Face");
  CHECK(wm::key_for(runs, 100.f, 20.f, 1.f, "Face") == base);
  CHECK(wm::key_for(runs, 100.01f, 20.f, 1.f, "Face") != base);
  CHECK(wm::key_for(runs, 100.f, 20.01f, 1.f, "Face") != base);
  CHECK(wm::key_for(runs, 100.f, 20.f, 1.01f, "Face") != base);
  CHECK(wm::key_for(runs, 100.f, 20.f, 1.f, "Other") != base);
  const std::vector<TextSpan> split{{"ab", Color{1, 2, 3, 255}},
                                    {"c", Color{1, 2, 3, 255}}};
  const std::vector<TextSpan> joined{{"abc", Color{1, 2, 3, 255}}};
  CHECK(wm::key_for(split, 100.f, 20.f, 1.f, "Face") !=
        wm::key_for(joined, 100.f, 20.f, 1.f, "Face"));
}

TEST(wrap_key_is_a_view_and_store_copies) {
  namespace wm = afterhours::ui::detail::wrap_memo;
  wm::clear();
  std::vector<TextSpan> runs{{"aa bb cc", Color{9, 9, 9, 255}}};
  const auto view = wm::key_for(runs, 50.f, 20.f, 1.f, "Face");
  runs[0].text = "zz";
  // The view borrows the runs: it sees the mutation, so key_for made no
  // per-frame copy of the runs or their strings.
  CHECK(view.runs[0].text == "zz");
  runs[0].text = "aa bb cc";
  wm::store(view, {{{"sentinel", Color{9, 9, 9, 255}}}});
  runs[0].text = "changed after store";
  // Store materialised an owning key: the original runs still hit, the
  // mutated ones miss.
  const std::vector<TextSpan> original{{"aa bb cc", Color{9, 9, 9, 255}}};
  CHECK(wm::lookup(wm::key_for(original, 50.f, 20.f, 1.f, "Face")) !=
        nullptr);
  CHECK(wm::lookup(wm::key_for(runs, 50.f, 20.f, 1.f, "Face")) == nullptr);
  CHECK(wm::lookup(wm::key_for(original, 50.01f, 20.f, 1.f, "Face")) ==
        nullptr);
  wm::clear();
}

TEST(typed_measure_key_distinguishes_text_font_boundary) {
  int calls = 0;
  TextMeasureCache cache([&](std::string_view text, std::string_view font,
                             float size, float) {
    calls++;
    return Vector2Type{static_cast<float>(text.size()) * 10.f +
                           static_cast<float>(font.size()),
                       size};
  });
  const auto a = TextMeasureCache::Key::make("ab", "c", 20.f, 1.f);
  const auto b = TextMeasureCache::Key::make("abc", "", 20.f, 1.f);
  CHECK(a != b);
  CHECK(cache.measure(a).x == 21.f);
  CHECK(cache.measure(b).x == 30.f);
  CHECK(cache.measure(a).x == 21.f);
  CHECK(calls == 2);
  CHECK(cache.measure(TextMeasureCache::Key::make("ab", "c", 20.01f, 1.f)).x ==
        21.f);
  CHECK(calls == 3);
}

TEST(measure_cache_byte_stats_are_real) {
  TextMeasureCache cache([](std::string_view text, std::string_view,
                            float size, float) {
    return Vector2Type{static_cast<float>(text.size()) * 10.f, size};
  });
  // max_entries = 0 terminates and keeps room for one entry.
  cache.set_max_entries(0);
  CHECK(cache.byte_stats().budget_bytes == TextMeasureCache::ENTRY_COST);
  CHECK(cache.measure("aa", "face", 20.f).x == 20.f);
  CHECK(cache.measure("bb", "face", 20.f).x == 20.f);
  CHECK(cache.size() <= 1);

  cache.set_max_entries(2);
  const auto budget = cache.byte_stats().budget_bytes;
  CHECK(budget == 2 * TextMeasureCache::ENTRY_COST);
  (void)cache.measure("one", "face", 20.f);
  (void)cache.measure("two", "face", 20.f);
  (void)cache.measure("three", "face", 20.f);
  const auto stats = cache.byte_stats();
  CHECK(cache.size() <= 2);
  CHECK(stats.entries == cache.size());
  CHECK(stats.accounted_bytes == cache.accounted_bytes());
  CHECK(stats.budget_bytes == budget);
  CHECK(stats.evictions >= 1);
  CHECK(stats.hits == cache.hits());
  CHECK(stats.misses == cache.misses());

  // Heap string bytes are accounted: a long text costs more than the
  // fixed entry cost, and one longer than the whole budget is rejected
  // (counted) while measure still answers.
  TextMeasureCache roomy([](std::string_view text, std::string_view,
                            float size, float) {
    return Vector2Type{static_cast<float>(text.size()) * 10.f, size};
  });
  (void)roomy.measure("hi", "face", 20.f);
  const size_t short_bytes = roomy.accounted_bytes();
  roomy.clear();
  (void)roomy.measure(std::string(200, 'x'), "face", 20.f);
  CHECK(roomy.accounted_bytes() > short_bytes + 100);
  roomy.set_max_entries(1);
  const auto rejected_before = roomy.byte_stats().rejections;
  CHECK(roomy.measure(std::string(500, 'y'), "face", 20.f).x == 5000.f);
  CHECK(roomy.byte_stats().rejections > rejected_before);
}

static void check_lines_equal(
    const std::vector<afterhours::ui::detail::WrappedLine> &got,
    const std::vector<afterhours::ui::detail::WrappedLine> &expected) {
  CHECK(got.size() == expected.size());
  for (size_t i = 0; i < got.size() && i < expected.size(); i++) {
    CHECK(got[i].begin == expected[i].begin);
    CHECK(got[i].end == expected[i].end);
    CHECK(got[i].width == expected[i].width);
  }
}

static void check_chunking(const std::string &whole,
                           const std::vector<std::string> &chunks,
                           float width = 70.f) {
  auto expected = afterhours::ui::detail::wrap_lines(whole, width, measure10);
  afterhours::ui::detail::WrapChunkState state;
  std::vector<afterhours::ui::detail::WrappedLine> got;
  for (const auto &chunk : chunks) {
    auto lines = afterhours::ui::detail::wrap_chunk(state, chunk, width,
                                                    measure10);
    got.insert(got.end(), lines.begin(), lines.end());
  }
  auto tail =
      afterhours::ui::detail::finish_wrap_chunk(state, width, measure10);
  got.insert(got.end(), tail.begin(), tail.end());
  check_lines_equal(got, expected);
}

static void check_every_split(const std::string &whole, float width = 70.f) {
  for (size_t split = 0; split <= whole.size(); split++)
    check_chunking(whole, {whole.substr(0, split), whole.substr(split)},
                   width);
  std::vector<std::string> bytes;
  for (char c : whole)
    bytes.emplace_back(1, c);
  check_chunking(whole, bytes, width);
}

TEST(chunk_resume_matches_whole_text_wrap) {
  const std::string whole = "aaa bbb ccc\ndd ee\n\nlast word here";
  check_chunking(whole, {whole});
  check_chunking(whole, {"aaa b", "bb cc", "c\ndd ", "ee\n", "\nlast wo",
                         "rd here"});
  check_chunking(whole, {"", "aaa bbb ccc\n", "", "dd ee\n\nlast word here"});
  check_chunking("trailing newline\n", {"trailing new", "line\n"});
  check_chunking("", {""});
  check_chunking("", {});
  check_every_split(whole);
  check_every_split("  leading spaces and  double  spaces  ");
  check_every_split("abcdefghijklmnop rest of line");
  check_every_split("word");
  check_every_split("     ");
  check_every_split("aaa bbb ccc ddd eee fff ggg", 50.f);
}

TEST(chunk_crlf_split_across_chunks) {
  check_chunking("ab\r\ncd ef", {"ab\r", "\ncd ef"});
  check_chunking("aaa bbb\r\nccc ddd", {"aaa bbb\r", "\nccc ddd"});
  check_chunking("aaa bbb\r\nccc ddd", {"aaa bbb", "\r", "\n", "ccc ddd"});
  check_every_split("ab\r\ncd\r\n\r\nef gh");
  check_every_split("lone\rcarriage return here");
}

TEST(chunk_grapheme_split_across_chunks) {
  // e + combining acute, split between base and mark, and inside the
  // mark's UTF-8 bytes; a 4-byte emoji split mid-sequence.
  check_every_split("e\xCC\x81"
                    "e\xCC\x81"
                    "e\xCC\x81"
                    "e\xCC\x81"
                    "e\xCC\x81"
                    "e\xCC\x81"
                    "e\xCC\x81"
                    "e\xCC\x81 tail",
                    50.f);
  check_every_split("\xF0\x9F\x98\x80\xF0\x9F\x98\x80\xF0\x9F\x98\x80"
                    "\xF0\x9F\x98\x80\xF0\x9F\x98\x80 tail words",
                    50.f);
}

TEST(chunk_long_paragraph_emits_incrementally_and_stays_bounded) {
  std::string whole;
  for (int i = 0; i < 200; i++)
    whole += "aaa bbb ccc ";
  afterhours::ui::detail::WrapChunkState state;
  std::vector<afterhours::ui::detail::WrappedLine> got;
  size_t emitted_before_finish = 0;
  for (size_t pos = 0; pos < whole.size(); pos += 17) {
    auto lines = afterhours::ui::detail::wrap_chunk(
        state, std::string_view(whole).substr(pos, 17), 70.f, measure10);
    emitted_before_finish += lines.size();
    got.insert(got.end(), lines.begin(), lines.end());
    // Bounded by the current line + word, not the paragraph.
    CHECK(state.buffered_bytes() < 200);
  }
  CHECK(emitted_before_finish > 10);
  auto tail =
      afterhours::ui::detail::finish_wrap_chunk(state, 70.f, measure10);
  got.insert(got.end(), tail.begin(), tail.end());
  check_lines_equal(got,
                    afterhours::ui::detail::wrap_lines(whole, 70.f, measure10));
  // A stream ends once: finishing again, or feeding more, yields nothing.
  CHECK(
      afterhours::ui::detail::finish_wrap_chunk(state, 70.f, measure10)
          .empty());
  CHECK(afterhours::ui::detail::wrap_chunk(state, "more", 70.f, measure10)
            .empty());
}

TEST(chunk_width_change_mid_stream_keeps_locked_width) {
  const std::string whole = "aaa bbb ccc ddd eee fff";
  afterhours::ui::detail::WrapChunkState state;
  auto got = afterhours::ui::detail::wrap_chunk(state, "aaa bbb ccc ", 70.f,
                                                measure10);
  auto rest = afterhours::ui::detail::wrap_chunk(state, "ddd eee fff", 1000.f,
                                                 measure10);
  got.insert(got.end(), rest.begin(), rest.end());
  auto tail =
      afterhours::ui::detail::finish_wrap_chunk(state, 1000.f, measure10);
  got.insert(got.end(), tail.begin(), tail.end());
  check_lines_equal(got,
                    afterhours::ui::detail::wrap_lines(whole, 70.f, measure10));
}

TEST(chunk_nonpositive_width_matches_whole) {
  check_chunking("aaa bbb\nccc", {"aaa ", "bbb\nccc"}, 0.f);
  check_chunking("aaa bbb\nccc", {"aaa bbb\nccc"}, -5.f);
}

TEST(chunk_fuzz_matches_whole_with_weighted_measure) {
  auto weighted = [](const std::string &s) {
    float w = 0.f;
    for (char c : s)
      w += c == ' ' ? 3.f : c == 'i' ? 2.f : c == 'W' ? 17.f : 9.f;
    return w;
  };
  uint32_t rng = 12345;
  const auto next = [&] {
    rng = rng * 1664525u + 1013904223u;
    return rng >> 16;
  };
  const char alphabet[] = "abWi c\r\n\xCC\x81";
  for (int trial = 0; trial < 60; trial++) {
    std::string whole;
    const size_t len = next() % 60;
    for (size_t i = 0; i < len; i++)
      whole += alphabet[next() % (sizeof(alphabet) - 1)];
    const float width = 20.f + static_cast<float>(next() % 80);
    auto expected =
        afterhours::ui::detail::wrap_lines(whole, width, weighted);
    afterhours::ui::detail::WrapChunkState state;
    std::vector<afterhours::ui::detail::WrappedLine> got;
    for (size_t pos = 0; pos < whole.size();) {
      const size_t n = 1 + next() % 7;
      auto lines = afterhours::ui::detail::wrap_chunk(
          state, std::string_view(whole).substr(pos, n), width, weighted);
      got.insert(got.end(), lines.begin(), lines.end());
      pos += n;
    }
    auto tail = afterhours::ui::detail::finish_wrap_chunk(state, width,
                                                           weighted);
    got.insert(got.end(), tail.begin(), tail.end());
    check_lines_equal(got, expected);
  }
}

TEST(chunk_font_change_mid_stream_keeps_locked_font) {
  ui_test::ImmTestHarness harness;
  // Harness face measures chars * font_size * 0.5, so size 20 is 10px/char.
  const std::string whole = "aaa bbb ccc ddd eee fff";
  WrapChunkState state;
  auto got = wrap_text_chunk(state, "aaa bbb ccc ", 70.f, "Face", 20.f);
  auto rest = wrap_text_chunk(state, "ddd eee fff", 70.f, "Other", 40.f, 2.f);
  got.insert(got.end(), rest.begin(), rest.end());
  auto tail = finish_wrap_text_chunk(state, 70.f, "Other", 40.f, 2.f);
  got.insert(got.end(), tail.begin(), tail.end());
  check_lines_equal(got, wrap_text_lines(whole, 70.f, "Face", 20.f));
  CHECK(got.size() > 1);
}

int main() { return ui_test::run_registered_tests("text cache key/chunk"); }
