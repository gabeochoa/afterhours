// text_memo_test.cpp
// The caches in front of text measurement: the wrap memo, the backend
// measure memo and the shared TextMeasureCache. A cached answer is only
// valid for the exact question -- same text, same face, same size, same
// spacing -- and a font reload changes every answer at once.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/rendering.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// The wrap memo's key used to be runs + width only, so the same styled text
// at a different font size was served the first size's line breaks.
TEST(wrap_memo_does_not_serve_another_font_sizes_lines) {
  const std::vector<TextSpan> spans{{"zzq wwq vvq", Color{210, 220, 230, 255}}};
  auto render_at = [&](bool batched, float font_px) {
    ui_test::ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size({pixels(100), pixels(48)})
            .with_absolute_position(40, 50)
            .with_styled_label(spans)
            .with_font_size(pixels(font_px))
            .with_text_overflow(TextOverflow::Wrap)
            .with_text_inset(0));
    if (batched) h.render_batched();
    else h.render();
    return h.drawn("text").size();
  };
  for (bool batched : {false, true}) {
    // 11 chars at 10px/char = 110px in a 100px box wraps; at 5px/char it fits.
    CHECK(render_at(batched, 20.f) == 2);
    CHECK(render_at(batched, 10.f) == 1);
  }
}

// Reloading a font under a name it already holds must drop the measurements
// taken against the old face, including the shared TextMeasureCache.
TEST(font_reload_invalidates_cached_measurements) {
  ui_test::ImmTestHarness h;
  auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>();
  CHECK(cache != nullptr);
  if (!cache) return;
  cache->clear();
  (void)cache->measure("reload probe", "face", 20.f);
  (void)cache->measure("reload probe", "face", 20.f);
  CHECK(cache->hits() == 1);

  FontManager fm;
  fm.load_font("face", Font{});
  fm.load_font("face", Font{}); // the reload
  const auto misses_before = cache->misses();
  (void)cache->measure("reload probe", "face", 20.f);
  CHECK(cache->misses() == misses_before + 1);
}

// Styled-run placement. Backend measurement charges per call (spacing and
// kerning live between characters), so a run must start where the JOINED
// line's measurement puts it, not at the sum of the runs before it. In a
// monospace block the accumulated version visibly breaks the columns.
TEST(styled_runs_take_offsets_from_the_joined_line) {
  for (bool batched : {false, true}) {
    ui_test::ImmTestHarness h;
#ifdef AFTER_HOURS_BACKEND_NONE
    set_measure_text_fn([](const char *text, float font_size, float) {
      return Vector2Type{static_cast<float>(std::string_view(text ? text : "")
                                                .size()) *
                                 font_size * 0.5f +
                             6.f,
                         font_size};
    });
#endif
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size({pixels(300), pixels(48)})
            .with_absolute_position(40, 50)
            .with_styled_label({{"aa", Color{255, 0, 0, 255}},
                                {"bb", Color{0, 255, 0, 255}},
                                {"cc", Color{0, 0, 255, 255}}})
            .with_font_size(pixels(20))
            .with_text_inset(0)
            .with_alignment(TextAlignment::Left));
    if (batched) h.render_batched();
    else h.render();
    auto calls = h.drawn("text");
    CHECK(calls.size() == 3);
    if (calls.size() != 3) continue;
    // Joined prefixes at 10px/char + 6 per call: "bb" starts at
    // measure("aa") = 26, "cc" at measure("aabb") = 46 -- not the
    // accumulated 26 + measure("bb") = 52.
    CHECK_APPROX(calls[0].rect.x, 40.f);
    CHECK_APPROX(calls[1].rect.x, 66.f);
    CHECK_APPROX(calls[2].rect.x, 86.f);
  }
}

// The coverage query (hanabi #48). Under the none backend no face is loaded,
// so every codepoint reports missing; what is pinned here is the decoding,
// the dedup and the order. Real coverage is pinned against a real cmap in
// font_atlas_measure_test (sokol) and by the WM demo (raylib).
TEST(missing_codepoints_decodes_dedups_and_orders) {
  FontManager fm;
  CHECK(!fm.has_glyph("any", 'a'));
  const auto missing =
      fm.missing_codepoints("any", "\xe2\x86\xb5" "a" "\xe2\x86\xb5"
                                   "\xe2\x98\x85" "\xf0\x9f\x8e\x89");
  CHECK(missing.size() == 4);
  if (missing.size() != 4) return;
  CHECK(missing[0] == 0x21B5);
  CHECK(missing[1] == static_cast<uint32_t>('a'));
  CHECK(missing[2] == 0x2605);
  CHECK(missing[3] == 0x1F389);
  CHECK(fm.missing_codepoints("any", "").empty());
}

TEST(wrap_memo_key_covers_face_size_and_spacing) {
  namespace wm = afterhours::ui::detail::wrap_memo;
  const std::vector<TextSpan> runs{{"same text", Color{1, 2, 3, 255}}};
  const auto base = wm::key_for(runs, 100.f, 20.f, 1.f, "Face");
  CHECK(wm::key_for(runs, 100.f, 20.f, 1.f, "Face") == base);
  CHECK(wm::key_for(runs, 100.f, 21.f, 1.f, "Face") != base);
  CHECK(wm::key_for(runs, 100.f, 20.f, 2.f, "Face") != base);
  CHECK(wm::key_for(runs, 100.f, 20.f, 1.f, "Other") != base);
  CHECK(wm::key_for(runs, 101.f, 20.f, 1.f, "Face") != base);
}

TEST(wrap_memo_entries_die_with_the_measure_generation) {
  namespace wm = afterhours::ui::detail::wrap_memo;
  using afterhours::ui::detail::TextRunLine;
  const std::vector<TextSpan> runs{{"generation probe", Color{9, 9, 9, 255}}};
  const auto key = wm::key_for(runs, 100.f, 20.f, 1.f, "Face");
  wm::store(key, {TextRunLine{TextSpan{"generation probe", Color{}}}});
  CHECK(wm::lookup(key) != nullptr);
  afterhours::measure_memo::invalidate();
  CHECK(wm::lookup(key) == nullptr);
}

// WP-J03b residual. invalidate_measurements_for already existed, but the
// named cache behind it could only clear() whole, so reloading a document
// face threw away the UI font's measurements with it. The counting measure
// function is the witness: kept fonts must not be measured again, and the
// dropped one must see the new face's numbers.
TEST(invalidate_font_drops_one_face_and_keeps_the_rest) {
  int calls = 0;
  float scale = 1.f;
  TextMeasureCache cache([&](std::string_view text, std::string_view font,
                             float size, float) -> Vector2Type {
    calls++;
    const float per_char = font == "serif" ? 0.6f * scale : 0.4f;
    return {static_cast<float>(text.size()) * size * per_char, size};
  });
  (void)cache.measure("chapter one", "serif", 20.f);
  (void)cache.measure("chapter one", "serif", 28.f);
  (void)cache.measure("chapter one", "ui", 20.f);
  (void)cache.measure("status bar", "ui", 14.f);
  CHECK(cache.size() == 4);
  CHECK(calls == 4);

  CHECK(cache.invalidate_font("no such font") == 0);
  CHECK(cache.size() == 4);

  scale = 2.f; // the serif face was replaced by a wider one
  CHECK(cache.invalidate_font("serif") == 2);
  CHECK(cache.size() == 2);
  CHECK(cache.invalidate_font("serif") == 0); // already gone

  // The UI font never remeasures; the serif does, at the new width.
  CHECK_APPROX(cache.measure("chapter one", "ui", 20.f).x, 88.f);
  CHECK_APPROX(cache.measure("status bar", "ui", 14.f).x, 56.f);
  CHECK(calls == 4);
  CHECK_APPROX(cache.measure("chapter one", "serif", 20.f).x, 264.f);
  CHECK(calls == 5);
  CHECK(cache.hits() == 2);
  CHECK(cache.misses() == 5);
}

TEST(font_reload_keeps_other_fonts_in_the_shared_cache) {
  ui_test::ImmTestHarness h;
  auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>();
  CHECK(cache != nullptr);
  if (!cache) return;
  cache->clear();
  (void)cache->measure("document line", "serif", 20.f);
  (void)cache->measure("toolbar label", "ui", 14.f);

  FontManager fm;
  fm.load_font("serif", Font{});
  fm.load_font("ui", Font{});
  fm.load_font("serif", Font{}); // reload one face

  const auto hits = cache->hits();
  const auto misses = cache->misses();
  (void)cache->measure("toolbar label", "ui", 14.f);
  CHECK(cache->hits() == hits + 1); // survived the reload
  (void)cache->measure("document line", "serif", 20.f);
  CHECK(cache->misses() == misses + 1); // measured against the new face

  // Unloading is the same story, and a first load still drops nothing.
  CHECK(fm.unload_font("serif"));
  const auto misses2 = cache->misses();
  (void)cache->measure("document line", "serif", 20.f);
  CHECK(cache->misses() == misses2 + 1);
  const auto hits2 = cache->hits();
  (void)cache->measure("toolbar label", "ui", 14.f);
  CHECK(cache->hits() == hits2 + 1);
}

// Eviction and pruning used to leave the generation map behind; the font
// metadata that replaced it must not resurrect entries or count ghosts.
TEST(invalidate_font_does_not_count_evicted_or_pruned_entries) {
  TextMeasureCache cache([](std::string_view text, std::string_view,
                            float size, float) -> Vector2Type {
    return {static_cast<float>(text.size()) * size, size};
  });
  cache.set_max_entries(2);
  (void)cache.measure("a", "serif", 10.f);
  (void)cache.measure("bb", "serif", 10.f);
  (void)cache.measure("ccc", "ui", 10.f); // evicts the serif LRU entry
  CHECK(cache.size() == 2);
  CHECK(cache.invalidate_font("serif") == 1);
  CHECK(cache.size() == 1);

  cache.set_max_age(1);
  cache.end_frame();
  cache.end_frame();
  cache.prune();
  CHECK(cache.size() == 0);
  CHECK(cache.invalidate_font("ui") == 0);
}

// WP-S26. Auto-fit binary-searches the font size and every step measures --
// a wrapping label wraps its words again at each candidate -- and it did
// that per label per frame. The counting backend measure is the perf test:
// the second frame must measure nothing, and it must answer with exactly
// the floats the search produced, because pixels are not allowed to move.
#ifdef AFTER_HOURS_BACKEND_NONE
namespace {
int fit_measures = 0;
float fit_scale = 1.f;
void count_measures() {
  fit_measures = 0;
  fit_scale = 1.f;
  set_measure_text_fn([](const char *text, float size, float) {
    fit_measures++;
    return Vector2Type{static_cast<float>(std::string_view(text ? text : "")
                                              .size()) *
                           size * 0.5f * fit_scale,
                       size};
  });
}
FontManager fit_fonts() {
  FontManager fm;
  fm.load_font("face", Font{});
  fm.load_font("other", Font{});
  fm.set_active("face");
  return fm;
}
} // namespace

TEST(auto_fit_measures_once_and_then_remembers) {
  ui_test::ImmTestHarness h;
  count_measures();
  FontManager fm = fit_fonts();
  const RectangleType box{40.f, 50.f, 220.f, 48.f};
  const auto first = position_text_ex(fm, "chapter one", box,
                                      TextAlignment::Left, {5.f, 5.f});
  const int searched = fit_measures;
  CHECK(searched > 5); // the binary search really ran
  for (int frame = 0; frame < 10; frame++) {
    const auto again = position_text_ex(fm, "chapter one", box,
                                        TextAlignment::Left, {5.f, 5.f});
    CHECK(again.rect.x == first.rect.x && again.rect.y == first.rect.y &&
          again.rect.width == first.rect.width &&
          again.rect.height == first.rect.height &&
          again.text_fits == first.text_fits);
  }
  CHECK(fit_measures == searched); // ten frames, no measures
  CHECK(fm.fit_cache.hits() == 10);

  // Moving the box is not a new question; placement comes from the answer.
  const auto moved = position_text_ex(
      fm, "chapter one", {140.f, 150.f, 220.f, 48.f}, TextAlignment::Right,
      {5.f, 5.f});
  CHECK(fit_measures == searched);
  CHECK(moved.rect.height == first.rect.height);
  CHECK(moved.rect.x > 140.f);

  // A box 0.01px wider is a new question. Quantising the key is how the
  // wrap memo served one box's lines for another.
  (void)position_text_ex(fm, "chapter one", {40.f, 50.f, 220.01f, 48.f},
                         TextAlignment::Left, {5.f, 5.f});
  CHECK(fit_measures > searched);

  // Recomputing after a clear gives the identical answer, so the cache is
  // remembering the search rather than approximating it.
  fm.fit_cache.clear();
  const auto redone = position_text_ex(fm, "chapter one", box,
                                       TextAlignment::Left, {5.f, 5.f});
  CHECK(redone.rect.height == first.rect.height &&
        redone.rect.y == first.rect.y && redone.text_fits == first.text_fits);
}

TEST(wrapping_auto_fit_stops_rewrapping_every_frame) {
  ui_test::ImmTestHarness h;
  count_measures();
  FontManager fm = fit_fonts();
  const std::string text = "the quick brown fox jumps over the lazy dog again";
  const RectangleType box{0.f, 0.f, 300.f, 100.f};
  const auto first = position_text_ex(fm, text, box, TextAlignment::Left,
                                      {5.f, 5.f}, 0.f, 0.f, TextOverflow::Wrap);
  const int searched = fit_measures;
  CHECK(searched > 20); // words measured at every candidate size
  const auto again = position_text_ex(fm, text, box, TextAlignment::Left,
                                      {5.f, 5.f}, 0.f, 0.f, TextOverflow::Wrap);
  CHECK(fit_measures == searched);
  CHECK(again.rect.height == first.rect.height);

  // Overflow mode and letter spacing change the search, so they miss.
  (void)position_text_ex(fm, text, box, TextAlignment::Left, {5.f, 5.f}, 0.f,
                         0.f, TextOverflow::Clip);
  CHECK(fit_measures > searched);
  const int clipped = fit_measures;
  (void)position_text_ex(fm, text, box, TextAlignment::Left, {5.f, 5.f}, 0.f,
                         2.f, TextOverflow::Wrap);
  CHECK(fit_measures > clipped);
}

TEST(auto_fit_cache_dies_with_its_font) {
  ui_test::ImmTestHarness h;
  count_measures();
  FontManager fm = fit_fonts();
  const RectangleType box{0.f, 0.f, 220.f, 48.f};
  const auto ask = [&] {
    return position_text_ex(fm, "chapter one", box, TextAlignment::Left,
                            {5.f, 5.f});
  };
  const auto first = ask();
  fm.set_active("other");
  (void)ask();
  fm.set_active("face");
  CHECK(fm.fit_cache.size() == 2);

  // Dropping one face keeps the other's fit.
  CHECK(fm.fit_cache.invalidate_font("face") == 1);
  fm.set_active("other");
  const int before = fit_measures;
  (void)ask();
  CHECK(fit_measures == before);
  fm.set_active("face");
  (void)ask();
  CHECK(fit_measures > before);

  // A reload under the same name must see the new face's numbers: twice the
  // advance fits at about half the size, not the size the old face earned.
  fit_scale = 2.f;
  fm.load_font("face", Font{});
  const auto reloaded = ask();
  CHECK(reloaded.rect.height < first.rect.height * 0.75f);

  // And an explicit size was never in the cache to begin with.
  const int explicit_before = fit_measures;
  (void)position_text_ex(fm, "chapter one", box, TextAlignment::Left,
                         {5.f, 5.f}, 20.f);
  (void)position_text_ex(fm, "chapter one", box, TextAlignment::Left,
                         {5.f, 5.f}, 20.f);
  CHECK(fit_measures > explicit_before);
}
#endif

TEST(text_fit_cache_stays_bounded_and_verifies_its_question) {
  TextFitCache cache;
  std::vector<std::string> texts;
  for (size_t i = 0; i < TextFitCache::kMaxEntries + 40; i++)
    texts.push_back("label " + std::to_string(i));
  for (const auto &text : texts)
    cache.store({text, "face", 100.f, 40.f, 0.f, 1.f, 1.f, 0, 0},
                {12.f, true, {50.f, 12.f}});
  CHECK(cache.size() == TextFitCache::kMaxEntries);
  CHECK(!cache.lookup({texts.front(), "face", 100.f, 40.f, 0.f, 1.f, 1.f, 0, 0}));
  CHECK(cache.lookup({texts.back(), "face", 100.f, 40.f, 0.f, 1.f, 1.f, 0, 0})
            .has_value());
  // The generation is part of the question, so a reload can't be served.
  CHECK(!cache.lookup({texts.back(), "face", 100.f, 40.f, 0.f, 1.f, 1.f, 0, 1}));
  CHECK(cache.invalidate_font("nobody") == 0);
}

int main() { return ui_test::run_registered_tests("text memo"); }
