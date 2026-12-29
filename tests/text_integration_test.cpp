// Combinations no single text branch could test: a family script with em
// tracking and tabular digits in prepared text, a grown line in a short
// box, rects for a scaled label, and a configured length cap on a field
// that changes shape.
#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/text_input/state.h>

#include <cmath>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;

namespace {
Vector2Type face_measure(std::string_view text, float size, float spacing) {
  if (text.empty())
    return {0.f, size};
  float w = 0.f;
  for (char c : text) {
    if (c == '1')
      w += size * 0.3f;
    else if (c == '8')
      w += size * 0.6f;
    else if (c >= '0' && c <= '9')
      w += size * 0.55f;
    else if (c == ' ')
      w += size * 0.25f;
    else
      w += size * 0.5f;
  }
  return {w + spacing * static_cast<float>(text.size() - 1), size};
}
void install_face() {
  set_measure_text_fn([](const char *text, float size, float spacing) {
    return face_measure(text ? text : "", size, spacing);
  });
  if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>()) {
    cache->set_measure_function(
        [](std::string_view text, std::string_view, float size, float spacing) {
          return face_measure(text, size, spacing);
        });
    cache->clear();
  }
  afterhours::ui::detail::wrap_memo::clear();
}
void check_near(float got, float want, const char *what) {
  ui_test::check(std::fabs(got - want) < 0.01f, what, __FILE__, __LINE__);
  if (std::fabs(got - want) >= 0.01f)
    fprintf(stderr, "        %s: got %.3f vs %.3f\n", what, got, want);
}
const Color INK{230, 230, 230, 255};
} // namespace

TEST(a_family_script_keeps_its_face_tracking_and_cells_when_prepared) {
  ImmTestHarness h;
  install_face();
  FontManager &fonts = *h.render_font();
  if (!fonts.has_family("sans")) {
    fonts.register_family_font("sans", 400, false, Font{});
    fonts.register_family_font("sans", 700, true, Font{});
  }
  if (!fonts.has_family("mono")) {
    fonts.register_family_font("mono", 400, false, Font{});
    fonts.register_family_font("mono", 700, false, Font{});
  }
  TextSpan script{.text = "11",
                  .color = INK,
                  .weight = colors::FontWeight::SemiBold,
                  .face = "mono",
                  .italic = true,
                  .underline = true,
                  .background_color = Color{246, 205, 84, 255},
                  .baseline = TextBaseline::Superscript};
  PreparedTextRequest request;
  request.spans = {TextSpan{"H", INK}, script, TextSpan{"\ncc", INK}};
  request.width = 400.f;
  request.font = "sans";
  request.font_size = 20.f;
  request.inset = Vector2Type{0.f, 0.f};
  request.advance = TextAdvance{0.1f, true};
  const PreparedText p = prepare_text(fonts, request);
  CHECK(p.lines.size() == 2);
  if (p.lines.size() != 2 || p.lines[0].runs.size() != 2)
    return;
  const PreparedTextRun &run = p.lines[0].runs[1];
  // Semibold mono has no semibold or italic file, so it takes the bold.
  CHECK(run.font_name == fonts.resolved_face("mono", 600, true)->name);
  check_near(run.font_size, 14.f, "script size");
  check_near(run.spacing, 1.4f, "em tracking follows the script");
  // Two tabular cells of 8.4 and one 1.4 gap.
  check_near(run.advance, 18.2f, "tabular script advance");
  CHECK(run.background && run.rules.size() == 1);
  if (run.background) {
    check_near(run.background->x, 10.f, "band x");
    check_near(run.background->y, 0.f, "band follows the grown line");
    check_near(run.background->height, 14.f, "band height");
  }
  check_near(p.lines[0].rect.height, 21.2f, "first line grew a little");
  check_near(p.laid_out_height(), 41.2f, "prepared height sums its lines");
  const auto rects = p.rects_for(1, 3);
  CHECK(rects.size() == 1);
  if (!rects.empty()) {
    check_near(rects[0].width, 18.2f, "script rect uses tabular cells");
    check_near(rects[0].height, 21.2f, "script rect is its line");
  }

  // Em and pixels agree at 20px here (both spacing 1) and differ for the
  // script, so the cache must not serve one layout for the other.
  PreparedTextCache cache;
  PreparedTextRequest small = request;
  small.spans = {TextSpan{.text = "aaaa",
                          .color = INK,
                          .baseline = TextBaseline::Superscript}};
  small.advance = TextAdvance{0.05f, false};
  const float em_width = cache.prepare(fonts, small).laid_out_size().x;
  small.advance = {};
  const float pixel_width = cache.prepare(fonts, small).laid_out_size().x;
  CHECK(cache.misses() == 2);
  check_near(em_width, 30.1f, "em script width");
  check_near(pixel_width, 31.f, "pixel script width");
}

TEST(a_partly_fitting_line_after_a_grown_one_still_clips) {
  ImmTestHarness h;
  install_face();
  PreparedTextRequest request;
  request.spans = {TextSpan{.text = "H", .color = INK, .size_scale = 2.f},
                   TextSpan{"\ncc\ndd", INK}};
  request.width = 400.f;
  request.height = 50.f;
  request.font = UIComponent::DEFAULT_FONT;
  request.font_size = 20.f;
  request.inset = Vector2Type{0.f, 0.f};
  const PreparedText p = prepare_text(*h.render_font(), request);
  CHECK(p.lines.size() == 3);
  if (p.lines.size() != 3)
    return;
  check_near(p.lines[0].rect.height, 40.f, "big line");
  CHECK(p.lines[0].drawn && p.lines[1].drawn && !p.lines[2].drawn);
  CHECK(p.truncated);
  CHECK(!p.rects_for(p.lines[1].begin, p.lines[1].end).empty());
  CHECK(p.rects_for(p.lines[2].begin, p.lines[2].end).empty());
  check_near(p.laid_out_height(), 80.f, "height counts the dropped line");
}

TEST(text_rects_follow_a_scaled_labels_type) {
  ImmTestHarness h;
  install_face();
  h.begin_frame();
  auto el = div(h.context(), mk(h.root(), 0),
                ComponentConfig{}
                    .with_size({pixels(400), pixels(80)})
                    .with_absolute_position(0, 0)
                    .with_corner_radius(0)
                    .with_skip_grid_snap(true)
                    .with_transparent_bg()
                    .with_label("Ag\nBg")
                    .with_font(UIComponent::DEFAULT_FONT, pixels(20))
                    .with_text_inset(0)
                    .with_alignment(TextAlignment::Left)
                    .with_line_height(pixels(25))
                    .with_scale(2.f));
  h.layout_only();
  const auto rects =
      text_rects(el.ent(), 0, 5, *h.render_font(), h.context().theme, 600.f);
  CHECK(rects.size() == 2);
  if (rects.size() != 2)
    return;
  check_near(rects[0].width, 41.f, "scaled glyphs");
  check_near(rects[0].height, 50.f, "scaled row");
  check_near(rects[1].y - rects[0].y, 50.f, "rows stack at the scaled pin");
}

TEST(a_configured_cap_and_a_callers_cap_both_survive_a_switch) {
  ti::HasTextInputState state;
  const auto draw = [&](bool multiline, std::optional<size_t> cap) {
    // What both widgets do before they drain an edit.
    state.set_multiline(multiline);
    state.apply_config_max_length(cap);
  };
  draw(false, 3);
  CHECK(state.max_length == 3);
  draw(true, 3);
  CHECK(state.max_length == 3 && state.multiline);
  // Removing it from the config hands the shape's default back.
  draw(true, std::nullopt);
  CHECK(state.max_length == 0);
  draw(false, std::nullopt);
  CHECK(state.max_length == 256);
  // A cap set on the state itself is not the config's to overwrite.
  draw(true, std::nullopt);
  state.max_length = 10;
  draw(false, std::nullopt);
  CHECK(state.max_length == 10);
  draw(true, std::nullopt);
  CHECK(state.max_length == 10);
}
TEST(overrides_carry_every_text_field) {
  ComponentConfig overrides;
  overrides.with_letter_spacing_em(0.12f)
      .with_tabular_numbers()
      .with_focus_ring_dotted()
      .with_mask_char("•")
      .with_max_length(7)
      .with_caret_on_replace(CaretOnReplace::End)
      .with_caret(Color{1, 2, 3, 255}, 3.f)
      .with_selection_color(Color{4, 5, 6, 128})
      .with_multiline()
      .with_border(Color{7, 8, 9, 255}, 1.f, BorderDashPattern{{3.f, 2.f}});
  const ComponentConfig merged = ComponentConfig{}.apply_overrides(overrides);
  CHECK(merged.letter_spacing_em == 0.12f && merged.tabular_numbers == true);
  CHECK(merged.focus_ring_dotted == true && merged.mask_char == "•");
  CHECK(merged.max_length == 7 && merged.text_multiline);
  CHECK(merged.text_caret_on_replace == CaretOnReplace::End);
  CHECK(merged.text_caret_width == 3.f && merged.text_caret_color.has_value());
  CHECK(merged.text_selection_color.has_value());
  CHECK(merged.border_config.has_value() &&
        merged.border_config->top.dash.count == 2);
}

int main() { return ui_test::run_registered_tests("text integration"); }
