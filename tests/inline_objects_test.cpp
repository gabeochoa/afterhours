// Inline objects: tokens, measurement, wrapping, and translations.
//
// A deterministic measure (10px a byte) keeps the arithmetic exact. The
// object replacement character is three bytes on purpose -- if any path
// measures it as text instead of as a box, these numbers move.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/translation.h>
#include <afterhours/src/plugins/ui/arabic_shaping.h>
#include <afterhours/src/plugins/ui/inline_objects.h>
#include <afterhours/src/plugins/ui/rendering.h>

using namespace afterhours;
using namespace afterhours::ui;

namespace {
auto measure10 = [](const std::string &s, colors::FontWeight) {
  return static_cast<float>(s.size()) * 10.f;
};
constexpr float kEm = 20.f;

void register_watermelon() {
  register_inline_object("model:watermelon",
                         InlineObjectEntry{1.5f, "watermelon", {}, {}});
  register_inline_object("icon:coin", InlineObjectEntry{1.f, "coin", {}, {}});
}
float line_width(const std::vector<TextSpan> &line) {
  float w = 0.f;
  ui::detail::text_run_offsets(line, measure10, w, kEm);
  return w;
}
} // namespace

TEST(tokens_become_boxes_and_brackets_stay_text) {
  register_watermelon();
  const auto spans =
      parse_inline_text("Click the [model:watermelon] to go home", {});
  CHECK(spans.size() == 3);
  CHECK(spans[0].text == "Click the ");
  CHECK(spans[1].object && spans[1].object->key == "model:watermelon");
  CHECK(spans[1].text == kInlineObjectText);
  CHECK(spans[2].text == " to go home");
  CHECK(inline_alt_text(spans) == "Click the watermelon to go home");

  // Unknown and malformed tokens stay visible, and [[ escapes.
  const auto odd = parse_inline_text("[model:ghost] [not a token] [[x]", {});
  CHECK(odd.size() == 1);
  CHECK(odd[0].text == "[model:ghost] [not a token] [x]");
}

TEST(an_object_measures_as_its_box) {
  register_watermelon();
  const auto spans = parse_inline_text("a [model:watermelon] b", {});
  // "a " + " b" is 40px of text, the watermelon is 1.5em of 20.
  CHECK(line_width(spans) == 70.f);
  float total = 0.f;
  const auto offsets = ui::detail::text_run_offsets(spans, measure10, total, kEm);
  CHECK(offsets[1] == 20.f);
  CHECK(offsets[2] == 50.f);
}

TEST(wrapping_moves_the_whole_object) {
  register_watermelon();
  const auto spans =
      parse_inline_text("home is [model:watermelon] that way", {});
  const auto lines = ui::detail::wrap_runs_to_width(spans, 90.f, measure10, kEm);
  CHECK(lines.size() >= 2);
  int objects = 0;
  for (const auto &line : lines) {
    CHECK(line_width(line) <= 90.f);
    for (const auto &run : line)
      objects += run.object ? 1 : 0;
  }
  CHECK(objects == 1); // never split, never duplicated
}

TEST(ellipsis_drops_or_keeps_it_whole) {
  register_watermelon();
  const auto spans = parse_inline_text("go [model:watermelon] home now", {});
  const auto kept = ui::detail::ellipsize_runs(spans, 100.f, measure10, kEm);
  CHECK(has_inline_objects(kept));
  CHECK(line_width(kept) <= 100.f);
  const auto dropped = ui::detail::ellipsize_runs(spans, 60.f, measure10, kEm);
  CHECK(line_width(dropped) <= 60.f);
}

TEST(pseudo_locale_carries_objects) {
  register_watermelon();
  const auto spans = parse_inline_text("click [model:watermelon] now", {});
  const auto doubled = pseudo_localize_spans(spans, PseudoLocale::DoubleWords);
  int n = 0;
  for (const auto &s : doubled) n += s.object ? 1 : 0;
  CHECK(n == 2);
  const auto rtl = pseudo_localize_spans(spans, PseudoLocale::RtlWords);
  CHECK(has_inline_objects(rtl));
  CHECK(rtl.front().text.find("now") != std::string::npos);
}

enum struct Key { Home, Coins };
enum struct Param { Count };
enum struct FontID { Default };
struct FontNameGetter { std::string operator()(FontID) const { return "d"; } };

TEST(translations_may_move_tokens_but_not_lose_them) {
  using Plugin = translation::translation_plugin<Key, Param, FontID, FontNameGetter>;
  Plugin::LanguageMap ok;
  ok[translation::Language::English][Key::Home] =
      Plugin::TranslatableStringType("Click the [model:watermelon] to go home");
  // Japanese puts it first. That's the whole point of keeping it in the string.
  ok[translation::Language::Japanese][Key::Home] =
      Plugin::TranslatableStringType("[model:watermelon] wo osute kaeru");
  CHECK(Plugin::inline_token_problems(ok).empty());

  auto lost = ok;
  lost[translation::Language::Japanese][Key::Home] =
      Plugin::TranslatableStringType("kaeru");
  CHECK(Plugin::inline_token_problems(lost).size() == 1);

  auto renamed = ok;
  renamed[translation::Language::Japanese][Key::Home] =
      Plugin::TranslatableStringType("[model:suika] kaeru");
  CHECK(Plugin::inline_token_problems(renamed).size() == 1);
}

TEST(arabic_joins_and_reverses) {
  // سلام: seen-lam-alef-meem. The lam-alef ligates, so three glyphs come
  // out, and meem lands first because the word reads right to left.
  const auto visual = shape_arabic("سلام");
  CHECK(visual.find("\xEF\xBB\xBB") != std::string::npos ||
        visual.find("\xEF\xBB\xBC") != std::string::npos);
  CHECK(!contains_arabic("home"));
  CHECK(shape_arabic("home") == "home");
  // An object is a word of its own, so it changes sides with the sentence.
  register_watermelon();
  const auto spans = shape_spans(
      parse_inline_text("انقر على [model:watermelon] للعودة", {}));
  size_t object = spans.size();
  for (size_t i = 0; i < spans.size(); ++i)
    if (spans[i].object) object = i;
  CHECK(object > 0 && object < spans.size() - 1);
  CHECK(spans.back().text != "انقر"); // shaped, not logical
}

TEST(tokens_see_the_token_inside_stray_brackets) {
  register_watermelon();
  // parse_inline_text finds the coin here; token validation has to agree,
  // or a translation carrying stray brackets fails for a token it holds.
  const auto tokens = inline_tokens("[x[icon:coin]]");
  CHECK(tokens.size() == 1);
  if (tokens.size() == 1) CHECK(tokens[0] == "icon:coin");
  CHECK(inline_tokens("[[icon:coin]").empty());
}

TEST(arabic_lam_ligates_only_with_alef) {
  // U+0624 and U+0626 sit between the alefs in the code chart but aren't
  // alefs: they join normally instead of becoming lam-alef.
  CHECK(shape_arabic("\xD9\x84\xD8\xA4") == "\xEF\xBA\x86\xEF\xBB\x9F");
  CHECK(shape_arabic("\xD9\x84\xD8\xA6") == "\xEF\xBA\x8A\xEF\xBB\x9F");
  CHECK(shape_arabic("\xD9\x84\xD8\xA7") == "\xEF\xBB\xBB");
}

TEST(arabic_tatweel_keeps_its_neighbours_joined) {
  // Beh-tatweel-beh: the kashida stretches a join, so neither beh may
  // fall back to its isolated form.
  CHECK(shape_arabic("\xD8\xA8\xD9\x80\xD8\xA8") ==
        "\xEF\xBA\x90\xD9\x80\xEF\xBA\x91");
}

int main() { return ui_test::run_registered_tests("inline objects"); }
