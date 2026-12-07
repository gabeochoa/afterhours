#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/input_injector.h>
#include <afterhours/src/plugins/ui/access_key.h>
#include <afterhours/src/plugins/ui/menu.h>
#include <afterhours/src/plugins/ui/pseudo_locale.h>

#include <cmath>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;
using namespace afterhours::ui::imm;

namespace {

std::vector<MenuItem> two_rows() {
  return {MenuItem{"&File", "", false, false},
          MenuItem{"Safe", "", false, false}};
}

}

TEST(access_key_parse_marked_label) {
  const auto p = parse_access_key("&File");
  ui_test::check(p.has_access && p.display == "File" && p.underline_index == 0 &&
                    p.underline_length == 1 && p.key == "F",
                "&File -> File, underlined F", __FILE__, __LINE__);
  const auto q = parse_access_key("Saf&e");
  ui_test::check(q.display == "Safe" && q.underline_index == 3 &&
                    q.underline_length == 1 && q.key == "e",
                "Saf&e -> Safe, underlined e", __FILE__, __LINE__);
}

TEST(access_key_parse_escapes_and_plain) {
  const auto esc = parse_access_key("R&&D");
  ui_test::check(!esc.has_access && esc.display == "R&D",
                "&& is a literal ampersand, not a marker", __FILE__,
                __LINE__);
  const auto trail = parse_access_key("Save&");
  ui_test::check(!trail.has_access && trail.display == "Save&",
                "a trailing & has no char to mark and stays literal",
                __FILE__, __LINE__);
  const auto plain = parse_access_key("Plain");
  ui_test::check(!plain.has_access && plain.display == "Plain" &&
                    plain.underline_index == -1,
                "a label with no marker is unchanged", __FILE__, __LINE__);
  const auto rd = parse_access_key("R&D");
  ui_test::check(rd.has_access && rd.display == "RD" &&
                    rd.underline_index == 1 && rd.key == "D",
                "a bare & in existing copy now marks: R&D -> RD, Alt+D "
                "(write R&&D for the literal)",
                __FILE__, __LINE__);
  const auto later = parse_access_key("A&B&C");
  ui_test::check(later.display == "AB&C" && later.has_access &&
                    later.underline_index == 1,
                "only the first marker counts", __FILE__, __LINE__);
}

TEST(access_key_char_to_code) {
  ui_test::check(key_code_for_access_char('f') == keys::F &&
                    key_code_for_access_char('F') == keys::F,
                "letter case is ignored", __FILE__, __LINE__);
  ui_test::check(key_code_for_access_char('5') == keys::FIVE,
                "digit access chars work", __FILE__, __LINE__);
  ui_test::check(key_code_for_access_char('!') == 0,
                "non-key chars cannot be pressed", __FILE__, __LINE__);
}

TEST(access_key_underline_rect_covers_the_glyph) {
  const auto r = afterhours::ui::access_underline_rect(10.f, 20.f, 16.f, 8.f, 8.f);
  ui_test::check(ui_test::approx(r.x, 18.f) &&
                    ui_test::approx(r.y, 35.f) && ui_test::approx(r.width, 8.f) &&
                    ui_test::approx(r.height, 1.f),
                "1px line over the glyph at the line-box bottom", __FILE__,
                __LINE__);
}

TEST(menu_row_strips_marker_and_seeds_underline) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), two_rows(), Vector2Type{100, 100},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  auto row = UICollectionHolder::getEntityForID(h.find("menu_item_0")->id);
  const auto &lbl = row->get<HasLabel>();
  ui_test::check(lbl.label == "File" && lbl.underline_index == 0,
                "the marker is stripped and the index seeded", __FILE__,
                __LINE__);
  auto plain = UICollectionHolder::getEntityForID(h.find("menu_item_1")->id);
  ui_test::check(plain->get<HasLabel>().label == "Safe" &&
                    plain->get<HasLabel>().underline_index == -1,
                "a plain row gains no underline", __FILE__, __LINE__);
}

TEST(menu_alt_char_activates_the_row) {
  ImmTestHarness h;
  bool open = true;
  testing::input_injector::reset_all();
  testing::input_injector::set_key_held(keys::LEFT_ALT);
  testing::input_injector::set_key_down(keys::F);
  testing::input_injector::reset_frame();
  h.begin_frame();
  const int chosen =
      context_menu(h.context(), mk(h.root(), 0), two_rows(),
                   Vector2Type{100, 100}, open,
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(180), pixels(28)}));
  ui_test::check(chosen == 0, "Alt+F chooses the &File row", __FILE__,
                 __LINE__);
  testing::input_injector::reset_all();
}

TEST(menu_char_without_alt_activates_nothing) {
  ImmTestHarness h;
  bool open = true;
  testing::input_injector::set_key_down(keys::F);
  testing::input_injector::reset_frame();
  h.begin_frame();
  const int chosen =
      context_menu(h.context(), mk(h.root(), 0), two_rows(),
                   Vector2Type{100, 100}, open,
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(180), pixels(28)}));
  ui_test::check(chosen == kNoMenuSelection, "a bare F press does nothing",
                 __FILE__, __LINE__);
  testing::input_injector::reset_all();
}

TEST(underline_is_drawn_under_the_marked_glyph) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}.with_access_label("Saf&e").with_size(
          ComponentSize{pixels(120), pixels(24)}));
  const auto &calls = h.render();

  float text_x = -1.f, text_h = 0.f;
  for (const auto &c : h.drawn("text"))
    if (c.text == "Safe") {
      text_x = c.rect.x;
      text_h = c.rect.height;
    }
  ui_test::check(text_x >= 0.f, "the marked label renders", __FILE__,
                 __LINE__);
  bool found = false;
  for (const auto &c : calls) {
    if (c.op == "text" || c.rect.height != 1.f)
      continue;
    if (c.rect.x >= text_x && c.rect.x < text_x + 4.f * text_h * 0.5f)
      found = ui_test::approx(c.rect.x - text_x, 3.f * text_h * 0.5f) &&
              ui_test::approx(c.rect.width, text_h * 0.5f);
  }
  ui_test::check(found, "a 1px rect covers the e glyph", __FILE__, __LINE__);
}

TEST(plain_label_draws_no_underline) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}.with_label("Plain").with_size(
          ComponentSize{pixels(120), pixels(24)}));
  const auto &calls = h.render();
  bool found = false;
  for (const auto &c : calls)
    if (c.op != "text" && c.rect.height == 1.f)
      found = true;
  ui_test::check(!found, "no underline rect for a plain label", __FILE__,
                 __LINE__);
}

TEST(access_key_parse_utf8_mnemonics) {
  const auto e = parse_access_key("&Éditer");
  ui_test::check(e.has_access && e.display == "Éditer" &&
                    e.underline_index == 0 && e.underline_length == 2 &&
                    e.key == "É",
                "a precomposed É is one 2-byte grapheme, not one byte",
                __FILE__, __LINE__);
  const auto combining = parse_access_key("&e\xCC\x81" "diter");
  ui_test::check(combining.has_access && combining.display == "e\xCC\x81" "diter" &&
                    combining.underline_length == 3 &&
                    combining.key == "e\xCC\x81",
                "e + combining acute is one 3-byte grapheme", __FILE__,
                __LINE__);
  const auto cjk = parse_access_key("Saf&é");
  ui_test::check(cjk.display == "Safé" && cjk.underline_index == 3 &&
                    cjk.underline_length == 2 && cjk.key == "é",
                "the byte index lands on the grapheme after an ASCII "
                "prefix",
                __FILE__, __LINE__);
  const auto kana = parse_access_key("&ファイル");
  ui_test::check(kana.has_access && kana.display == "ファイル" &&
                    kana.underline_length == 3 && kana.key == "フ",
                "a CJK mnemonic marks the whole kana", __FILE__, __LINE__);
}

TEST(access_key_parse_rejects_non_mnemonic_graphemes) {
  const auto ctrl = parse_access_key("Save&\nnext");
  ui_test::check(!ctrl.has_access && ctrl.display == "Save&\nnext",
                "an & before a newline is literal, not a marker", __FILE__,
                __LINE__);
  const auto lone_mark = parse_access_key("&\xCC\x81" "x");
  ui_test::check(!lone_mark.has_access && lone_mark.display == "&\xCC\x81" "x",
                "an & before a lone combining mark is literal", __FILE__,
                __LINE__);
  const auto spaced = parse_access_key("Fish & Chips");
  ui_test::check(!spaced.has_access && spaced.display == "Fish & Chips",
                "an & before a space is literal copy, not a marker",
                __FILE__, __LINE__);
  const auto invalid = parse_access_key("&\xC3\x28");
  ui_test::check(!invalid.has_access && invalid.display == "&\xC3\x28",
                "an & before invalid UTF-8 is literal", __FILE__, __LINE__);
}

TEST(access_key_grapheme_to_code) {
  ui_test::check(key_code_for_access_key("É") == keys::E &&
                    key_code_for_access_key("e\xCC\x81") == keys::E &&
                    key_code_for_access_key("ñ") == keys::N &&
                    key_code_for_access_key("F") == keys::F,
                "accented Latin folds to its base letter's key", __FILE__,
                __LINE__);
  ui_test::check(key_code_for_access_key("フ") == 0 &&
                    key_code_for_access_key("!") == 0,
                "graphemes with no physical key underline only", __FILE__,
                __LINE__);
  ui_test::check(key_code_for_access_char(static_cast<char>(0xC3)) == 0,
                "a lone UTF-8 lead byte is not a key", __FILE__, __LINE__);
}

TEST(access_underline_span_rejects_stale_pairs) {
  const auto ok = access_underline_span("Safe", 3, 1);
  ui_test::check(ok && ok->begin == 3 && ok->end == 4,
                "a valid pair names its grapheme", __FILE__, __LINE__);
  ui_test::check(!access_underline_span("Safe", 99, 1) &&
                    !access_underline_span("Safe", 4, 1) &&
                    !access_underline_span("", 0, 0) &&
                    !access_underline_span("Safe", -1, 0),
                "an index past the (shrunken) text draws nothing instead "
                "of throwing",
                __FILE__, __LINE__);
  const auto utf8 = access_underline_span("Safé", 3, 2);
  ui_test::check(utf8 && utf8->begin == 3 && utf8->end == 5,
                "the span covers the whole multibyte grapheme", __FILE__,
                __LINE__);
  ui_test::check(!access_underline_span("Safé", 3, 1),
                "a length covering half a grapheme is stale and dropped",
                __FILE__, __LINE__);
  const auto snapped = access_underline_span("Safé", 4, 0);
  ui_test::check(snapped && snapped->begin == 3 && snapped->end == 5,
                "a length-0 pair derives the grapheme containing the "
                "index",
                __FILE__, __LINE__);
}

TEST(menu_alt_e_activates_accented_row) {
  ImmTestHarness h;
  bool open = true;
  testing::input_injector::reset_all();
  testing::input_injector::set_key_held(keys::LEFT_ALT);
  testing::input_injector::set_key_down(keys::E);
  testing::input_injector::reset_frame();
  h.begin_frame();
  const std::vector<MenuItem> items{
      MenuItem{"Safe", "", false, false},
      MenuItem{"&Éditer", "", false, false}};
  const int chosen =
      context_menu(h.context(), mk(h.root(), 0), items,
                   Vector2Type{100, 100}, open,
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(180), pixels(28)}));
  ui_test::check(chosen == 1, "Alt+E chooses the &Éditer row", __FILE__,
                 __LINE__);
  testing::input_injector::reset_all();
}

namespace {

// The 1px underline rect drawn for `text`, as (found, x_offset, width,
// y_offset_from_text_bottom). Mirrors the none backend's measure:
// 0.5 * font_size per byte, so a 2-byte grapheme measures 1.0 * height.
bool find_underline(ImmTestHarness &h, const std::vector<DrawCall> &calls,
                    const std::string &text, float expect_offset,
                    float expect_width) {
  float text_x = -1.f, text_y = 0.f, text_h = 0.f;
  for (const auto &c : h.drawn("text"))
    if (c.text == text) {
      text_x = c.rect.x;
      text_y = c.rect.y;
      text_h = c.rect.height;
    }
  if (text_x < 0.f)
    return false;
  for (const auto &c : calls) {
    if (c.op == "text" || c.rect.height != 1.f)
      continue;
    if (ui_test::approx(c.rect.x - text_x, expect_offset * text_h) &&
        ui_test::approx(c.rect.width, expect_width * text_h) &&
        ui_test::approx(c.rect.y, text_y + text_h - 1.f))
      return true;
  }
  return false;
}

struct PseudoGuard {
  explicit PseudoGuard(PseudoLocale mode) {
    UIStylingDefaults::get().set_pseudo_locale(mode);
  }
  ~PseudoGuard() { UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::None); }
};

} // namespace

TEST(batched_underline_is_drawn_under_the_marked_glyph) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}.with_access_label("Saf&e").with_size(
          ComponentSize{pixels(120), pixels(24)}));
  const auto &calls = h.render_batched();
  ui_test::check(find_underline(h, calls, "Safe", 1.5f, 0.5f),
                "the batched renderer underlines the e glyph", __FILE__,
                __LINE__);
}

TEST(batched_plain_label_draws_no_underline) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}.with_label("Plain").with_size(
          ComponentSize{pixels(120), pixels(24)}));
  const auto &calls = h.render_batched();
  bool found = false;
  for (const auto &c : calls)
    if (c.op != "text" && c.rect.height == 1.f)
      found = true;
  ui_test::check(!found, "no batched underline rect for a plain label",
                 __FILE__, __LINE__);
}

TEST(utf8_underline_covers_the_whole_grapheme) {
  // "Safé": the é is 2 bytes, so on the none backend's per-byte measure
  // its underline is 2 * 0.5 * height wide at a 3-byte prefix. The old
  // 1-byte substr measured half of that (and was invalid UTF-8).
  {
    ImmTestHarness h;
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}.with_access_label("Saf&é").with_size(
            ComponentSize{pixels(120), pixels(24)}));
    const auto &calls = h.render();
    ui_test::check(find_underline(h, calls, "Safé", 1.5f, 1.0f),
                  "immediate: underline spans both bytes of é", __FILE__,
                  __LINE__);
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}.with_access_label("Saf&é").with_size(
            ComponentSize{pixels(120), pixels(24)}));
    const auto &calls = h.render_batched();
    ui_test::check(find_underline(h, calls, "Safé", 1.5f, 1.0f),
                  "batched: underline spans both bytes of é", __FILE__,
                  __LINE__);
  }
}

TEST(with_label_and_overrides_reset_the_underline) {
  ComponentConfig cfg;
  cfg.with_access_label("Longer &things");
  ui_test::check(cfg.label_underline_index == 7 &&
                    cfg.label_underline_length == 1,
                "the access label seeds the pair", __FILE__, __LINE__);
  cfg.with_label("Hi");
  ui_test::check(cfg.label == "Hi" && cfg.label_underline_index == -1 &&
                    cfg.label_underline_length == 0,
                "with_label clears the pair with the text", __FILE__,
                __LINE__);

  const ComponentConfig base =
      ComponentConfig{}.with_access_label("Longer &things");
  const ComponentConfig merged =
      base.apply_overrides(ComponentConfig{}.with_label("Hi"));
  ui_test::check(merged.label == "Hi" &&
                    merged.label_underline_index == -1 &&
                    merged.label_underline_length == 0,
                "a plain short override does not inherit the index",
                __FILE__, __LINE__);

  const ComponentConfig plain_base = ComponentConfig{}.with_label("File");
  const ComponentConfig access_merged =
      plain_base.apply_overrides(ComponentConfig{}.with_access_label("&File"));
  ui_test::check(access_merged.label == "File" &&
                    access_merged.label_underline_index == 0 &&
                    access_merged.label_underline_length == 1,
                "an access override brings its underline even when the "
                "text is unchanged",
                __FILE__, __LINE__);
}

TEST(short_override_label_renders_without_underline_or_crash) {
  ImmTestHarness h;
  h.begin_frame();
  const ComponentConfig cfg =
      ComponentConfig{}
          .with_access_label("Longer &things")
          .with_size(ComponentSize{pixels(120), pixels(24)})
          .apply_overrides(ComponentConfig{}.with_label("Hi"));
  div(h.context(), mk(h.root(), 0), cfg);
  const auto &calls = h.render();
  bool text_seen = false, underline_seen = false;
  for (const auto &c : calls) {
    if (c.op == "text" && c.text == "Hi")
      text_seen = true;
    if (c.op != "text" && c.rect.height == 1.f)
      underline_seen = true;
  }
  ui_test::check(text_seen && !underline_seen,
                "the overridden short label draws plainly", __FILE__,
                __LINE__);
}

TEST(stale_underline_pair_never_crashes_either_renderer) {
  for (int batched = 0; batched < 2; ++batched) {
    ImmTestHarness h;
    h.begin_frame();
    auto el = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}.with_access_label("Saf&e").with_size(
                      ComponentSize{pixels(120), pixels(24)}));
    // Force the pre-fix failure shape: an index far past the text, and
    // a length that covers no grapheme.
    auto &lbl = el.ent().get<HasLabel>();
    lbl.underline_index = 99;
    lbl.underline_length = 42;
    const auto &calls = batched ? h.render_batched() : h.render();
    bool text_seen = false, underline_seen = false;
    for (const auto &c : calls) {
      if (c.op == "text" && c.text == "Safe")
        text_seen = true;
      if (c.op != "text" && c.rect.height == 1.f)
        underline_seen = true;
    }
    ui_test::check(text_seen && !underline_seen,
                  batched ? "batched: stale pair draws no underline"
                          : "immediate: stale pair draws no underline",
                  __FILE__, __LINE__);
  }
}

TEST(pseudo_localize_underline_index_remaps) {
  const auto parsed = parse_access_key("Save &changes");
  ui_test::check(parsed.display == "Save changes" &&
                    parsed.underline_index == 5,
                "fixture: c marked at byte 5", __FILE__, __LINE__);
  ui_test::check(pseudo_localize_underline_index(parsed.display, 5, 1,
                                                 PseudoLocale::DoubleWords) == 5,
                "doubling keeps the first copy's index", __FILE__, __LINE__);
  ui_test::check(pseudo_localize_underline_index(parsed.display, 5, 1,
                                                 PseudoLocale::RtlWords) == 0,
                "word reversal moves the mark with its word: changes "
                "lands first",
                __FILE__, __LINE__);
  // Length change: RtlWords collapses the double space, so the text
  // shrinks under the old offset; the remapped index points at the
  // same glyph in the shorter string.
  const auto spaced = parse_access_key("Save  &changes");
  ui_test::check(spaced.underline_index == 6, "fixture: c at byte 6",
                 __FILE__, __LINE__);
  ui_test::check(pseudo_localize_underline_index(spaced.display, 6, 1,
                                                 PseudoLocale::RtlWords) == 0,
                "the mark survives the length-changing rewrite", __FILE__,
                __LINE__);
  ui_test::check(pseudo_localize_underline_index("Safe", 3, 1,
                                                 PseudoLocale::RtlWords) == 3,
                "a single word keeps its index", __FILE__, __LINE__);
  ui_test::check(pseudo_localize_underline_index("Safe", 99, 1,
                                                 PseudoLocale::DoubleWords) == -1,
                "an out-of-range pair drops instead of remapping", __FILE__,
                __LINE__);
  ui_test::check(pseudo_localize_underline_index("Safe", 3, 1,
                                                 PseudoLocale::None) == 3 &&
                    pseudo_localize_underline_index("Safe", 99, 1,
                                                    PseudoLocale::None) == -1,
                "even unlocalized, a pair is bounds-checked against its "
                "text",
                __FILE__, __LINE__);
}

TEST(pseudo_localized_label_keeps_its_underline_on_the_glyph) {
  PseudoGuard guard(PseudoLocale::RtlWords);
  ImmTestHarness h;
  h.begin_frame();
  auto el = div(h.context(), mk(h.root(), 0),
                ComponentConfig{}.with_access_label("Save &changes")
                    .with_size(ComponentSize{pixels(300), pixels(24)}));
  const auto &lbl = el.ent().get<HasLabel>();
  ui_test::check(lbl.label == "changes Save" && lbl.underline_index == 0 &&
                    lbl.underline_length == 1,
                "the built label carries the remapped pair", __FILE__,
                __LINE__);
  const auto &calls = h.render();
  ui_test::check(find_underline(h, calls, "changes Save", 0.f, 0.5f),
                "the underline sits on the c of the reversed text",
                __FILE__, __LINE__);
}

TEST(pseudo_doubled_label_renders_its_underline) {
  PseudoGuard guard(PseudoLocale::DoubleWords);
  ImmTestHarness h;
  h.begin_frame();
  auto el = div(h.context(), mk(h.root(), 0),
                ComponentConfig{}.with_access_label("Save &changes")
                    .with_size(ComponentSize{pixels(400), pixels(24)}));
  const auto &lbl = el.ent().get<HasLabel>();
  ui_test::check(lbl.label == "Save changes Save changes" &&
                    lbl.underline_index == 5,
                "the doubled label keeps the first copy's index", __FILE__,
                __LINE__);
  const auto &calls = h.render();
  ui_test::check(
      find_underline(h, calls, "Save changes Save changes", 2.5f, 0.5f),
      "the underline sits on the first copy's c", __FILE__, __LINE__);
}

TEST(access_label_on_a_button_is_visual_only) {
  // Documented scope: Alt activation is menu-only. A button with an
  // access label underlines its F but Alt+F does not press it.
  ImmTestHarness h;
  testing::input_injector::reset_all();
  testing::input_injector::set_key_held(keys::LEFT_ALT);
  testing::input_injector::set_key_down(keys::F);
  testing::input_injector::reset_frame();
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    ComponentConfig{}.with_access_label("&File").with_size(
                        ComponentSize{pixels(120), pixels(24)}));
  ui_test::check(!btn, "Alt+F does not press a non-menu button", __FILE__,
                 __LINE__);
  const auto &calls = h.render();
  ui_test::check(find_underline(h, calls, "File", 0.f, 0.5f),
                "the button still draws the underline as a hint", __FILE__,
                __LINE__);
  testing::input_injector::reset_all();
}

int main() { return ui_test::run_registered_tests("access_key"); }
