// Em tracking, font tiers, tabular digits, scaled labels and the
// auto-fit floor. The measure stub here has real opinions -- a narrow 1,
// a wide 8, and spacing charged per gap the way raylib charges it --
// because the harness default ignores spacing entirely and would let
// every one of these pass while doing nothing.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/measure_config.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static Vector2Type face_measure(std::string_view text, float size,
                                float spacing) {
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
  w += spacing * static_cast<float>(text.size() - 1);
  return {w, size};
}

static void install_face(ui_test::ImmTestHarness &) {
  set_measure_text_fn([](const char *text, float size, float spacing) {
    return face_measure(text ? text : "", size, spacing);
  });
  if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>()) {
    cache->set_measure_function([](std::string_view text, std::string_view,
                                   float size, float spacing) {
      return face_measure(text, size, spacing);
    });
    cache->clear();
  }
}

static ComponentConfig box(const std::string &text, float size = 20.f) {
  return ComponentConfig{}
      .with_size({pixels(400), pixels(80)})
      .with_absolute_position(0, 0)
      .with_corner_radius(0)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(text)
      .with_font(UIComponent::DEFAULT_FONT, pixels(size))
      .with_text_inset(0)
      .with_alignment(TextAlignment::Right);
}

// Everything recorded as text, in paint order.
static std::vector<DrawCall> drawn_text(bool batched, ComponentConfig config) {
  ui_test::ImmTestHarness h;
  install_face(h);
  h.begin_frame();
  div(h.context(), mk(h.root(), 0), config);
  if (batched)
    h.render_batched();
  else
    h.render();
  return h.drawn("text");
}

TEST(em_tracking_has_no_constant_in_it) {
  // The none backend takes raylib's convention: the argument is the gap.
  CHECK_APPROX(tracking_em(20.f, 0.05f), 1.f);
  CHECK_APPROX(tracking_em(40.f, 0.05f), 2.f);
  CHECK_APPROX(tracking_em(20.f, 0.f), 0.f); // the face's own advances
  CHECK_APPROX(tracking_em(20.f, -0.02f), -0.4f);
  // Nobody who didn't ask moves: the default is still 1 + pixels.
  CHECK_APPROX(TextAdvance{}.spacing(20.f, 0.f), 1.f);
  CHECK_APPROX(TextAdvance{}.spacing(20.f, 3.f), 4.f);
  CHECK_APPROX((TextAdvance{0.1f, false}.spacing(20.f, 3.f)), 2.f);
  // A broken size falls back to the historical constant.
  CHECK_APPROX(tracking_em(0.f, 0.1f), 1.f);
}

TEST(em_tracking_moves_measure_and_both_renderers_the_same) {
  for (bool batched : {false, true}) {
    const auto plain = drawn_text(batched, box("ABCD"));
    const auto em = drawn_text(batched, box("ABCD").with_letter_spacing_em(0.1f));
    const auto zero = drawn_text(batched, box("ABCD").with_letter_spacing_em(0.f));
    CHECK(plain.size() == 1 && em.size() == 1 && zero.size() == 1);
    if (plain.empty() || em.empty() || zero.empty())
      continue;
    // Right-aligned in 400: 4*10 glyphs + 3 gaps.
    CHECK_APPROX(plain[0].rect.x, 400.f - 43.f); // 1px constant
    CHECK_APPROX(em[0].rect.x, 400.f - 46.f);    // 0.1em of 20 = 2 a gap
    CHECK_APPROX(zero[0].rect.x, 400.f - 40.f);  // constant gone
  }
  // The same em at double the size is double the gap, in layout too.
  ui_test::ImmTestHarness h;
  install_face(h);
  const auto small = ComponentConfig{}.with_label("ABCD").with_text_inset(0)
      .with_size({Size{.dim = Dim::Text}, Size{.dim = Dim::Text}})
      .with_font_size(pixels(20)).with_letter_spacing_em(0.1f);
  auto large = small;
  large.with_font_size(pixels(40));
  CHECK_APPROX(measure_config(small, 500).size.x, 46.f);
  CHECK_APPROX(measure_config(large, 500).size.x, 92.f);
}

TEST(tabular_digits_line_up_in_measure_and_draw) {
  ui_test::ImmTestHarness h;
  install_face(h);
  const auto config = [](const char *text, bool tabular) {
    return ComponentConfig{}.with_label(text).with_text_inset(0)
        .with_size({Size{.dim = Dim::Text}, Size{.dim = Dim::Text}})
        .with_font_size(pixels(20)).with_tabular_numbers(tabular);
  };
  // Proportional 1s really are narrower here, or the rest proves nothing.
  CHECK(measure_config(config("x111x", false), 500).size.x <
        measure_config(config("x888x", false), 500).size.x - 10.f);
  CHECK_APPROX(measure_config(config("x111x", true), 500).size.x,
               measure_config(config("x888x", true), 500).size.x);
  CHECK_APPROX(measure_config(config("x1,111.11x", true), 500).size.x,
               measure_config(config("x8,888.88x", true), 500).size.x);

  for (bool batched : {false, true}) {
    const auto ones = drawn_text(batched, box("x111x").with_tabular_numbers());
    const auto eights = drawn_text(batched, box("x888x").with_tabular_numbers());
    CHECK(ones.size() == 5 && eights.size() == 5); // x, digit, digit, digit, x
    if (ones.size() != 5 || eights.size() != 5)
      continue;
    // The letters around the number cannot tell which digits they hold.
    CHECK_APPROX(ones.front().rect.x, eights.front().rect.x);
    CHECK_APPROX(ones.back().rect.x, eights.back().rect.x);
    // A 1 sits centred in its cell rather than hugging the left of it.
    CHECK(ones[1].rect.x > eights[1].rect.x + 2.f);
    CHECK_APPROX(ones[1].rect.x - eights[1].rect.x, 3.f); // (12-6)/2
  }
}

TEST(tabular_and_em_survive_styled_runs_and_wrapping) {
  for (bool batched : {false, true}) {
    const auto styled = [](const char *digits) {
      auto c = box("");
      c.with_styled_label({TextSpan{.text = "x", .color = Color{255, 255, 255, 255}},
                           TextSpan{.text = digits, .color = Color{255, 0, 0, 255}},
                           TextSpan{.text = "x", .color = Color{255, 255, 255, 255}}});
      return c.with_tabular_numbers();
    };
    const auto ones = drawn_text(batched, styled("111"));
    const auto eights = drawn_text(batched, styled("888"));
    CHECK(!ones.empty() && ones.size() == eights.size());
    if (ones.empty() || ones.size() != eights.size())
      continue;
    CHECK_APPROX(ones.front().rect.x, eights.front().rect.x);
    CHECK_APPROX(ones.back().rect.x, eights.back().rect.x);
  }
  // Wider digits wrap sooner; a cached plain wrap must not answer here.
  ui_test::ImmTestHarness h;
  install_face(h);
  const float spacing = 1.f;
  const auto plain = ui::measure_text_wrapped("1111 1111", 70.f,
      UIComponent::DEFAULT_FONT, 20.f, spacing, {}, false);
  const auto tabular = ui::measure_text_wrapped("1111 1111", 70.f,
      UIComponent::DEFAULT_FONT, 20.f, spacing, {}, true);
  CHECK(plain.line_count == 1);
  CHECK(tabular.line_count == 2);
}

TEST(a_font_tier_applies_weight_tracking_and_leading) {
  auto &theme = ThemeDefaults::get().theme;
  const FontTiers old = theme.font_tiers;
  theme.font_tiers.large = FontTier{colors::FontWeight::Bold, 0.08f, 2.f};
  const auto config = ComponentConfig{}.with_label("One\nTwo")
      .with_text_inset(0)
      .with_size({Size{.dim = Dim::Text}, Size{.dim = Dim::Text}})
      .with_font_tier(FontSize::Large);
  CHECK(config.font_weight == colors::FontWeight::Bold);
  CHECK(config.letter_spacing_em.has_value());
  CHECK_APPROX(config.letter_spacing_em.value_or(0.f), 0.08f);
  CHECK(config.text_area_line_height.has_value());

  ui_test::ImmTestHarness h;
  install_face(h);
  const float size_px = theme.font_sizing.get(FontSize::Large) * 600.f / 720.f;
  // Two rows at leading 2, not two rows at the face's own line.
  CHECK_APPROX(measure_config(config, 500).size.y, 2.f * 2.f * size_px);
  // Size-only tiering keeps its old meaning.
  const auto sized = ComponentConfig{}.with_font_size(FontSize::Large);
  CHECK(!sized.letter_spacing_em.has_value());
  CHECK(!sized.text_area_line_height.has_value());
  CHECK(sized.font_weight == colors::FontWeight::Regular);
  // A later builder still wins for the one thing it names.
  auto overridden = config;
  overridden.with_font_weight(colors::FontWeight::Light).with_letter_spacing(3.f);
  CHECK(overridden.font_weight == colors::FontWeight::Light);
  CHECK(!overridden.letter_spacing_em.has_value());
  theme.font_tiers = old;

  // The rows the renderer draws stack at the leading, both renderers.
  theme.font_tiers.medium = FontTier{colors::FontWeight::Regular, 0.f, 2.f};
  for (bool batched : {false, true}) {
    auto c = box("One\nTwo");
    c.with_font_tier(FontSize::Medium).with_size({pixels(400), pixels(200)});
    const auto lines = drawn_text(batched, c);
    CHECK(lines.size() == 2);
    if (lines.size() != 2)
      continue;
    const float font_px = lines[0].rect.height;
    CHECK(font_px > 0.f);
    CHECK_APPROX(lines[1].rect.y - lines[0].rect.y, 2.f * font_px);
  }
  theme.font_tiers = old;
}

TEST(overrides_can_say_zero_em_and_not_tabular) {
  const auto base = ComponentConfig{}.with_letter_spacing(4.f).with_tabular_numbers();
  const auto merged = base.apply_overrides(
      ComponentConfig{}.with_letter_spacing_em(0.f).with_tabular_numbers(false));
  CHECK(merged.letter_spacing_em.has_value());
  CHECK(!merged.letter_spacing.has_value());
  CHECK(merged.tabular_numbers.has_value() && !*merged.tabular_numbers);
  const auto back = merged.apply_overrides(ComponentConfig{}.with_letter_spacing(2.f));
  CHECK(!back.letter_spacing_em.has_value());
  CHECK_APPROX(back.letter_spacing.value_or(0.f), 2.f);
  // An untouched override changes nothing.
  const auto kept = base.apply_overrides(ComponentConfig{});
  CHECK(kept.tabular_numbers.value_or(false));
  CHECK_APPROX(kept.letter_spacing.value_or(0.f), 4.f);
}

static std::vector<DrawCall> drawn_scaled(bool batched, bool ancestor) {
  ui_test::ImmTestHarness h;
  install_face(h);
  h.begin_frame();
  if (ancestor) {
    auto parent = div(h.context(), mk(h.root(), 0),
        ComponentConfig{}.with_size({pixels(400), pixels(200)})
            .with_absolute_position(0, 0).with_scale(2.f)
            .with_transparent_bg().with_skip_grid_snap(true));
    div(h.context(), mk(parent.ent(), 0),
        box("Ag\nBg").with_size({pixels(200), pixels(100)})
            .with_alignment(TextAlignment::Left).with_line_height(pixels(25)));
  } else {
    div(h.context(), mk(h.root(), 0),
        box("Ag\nBg").with_scale(2.f).with_alignment(TextAlignment::Left)
            .with_line_height(pixels(25)));
  }
  if (batched)
    h.render_batched();
  else
    h.render();
  return h.drawn("text");
}

TEST(a_scaled_label_scales_its_type_and_its_rows) {
  for (bool batched : {false, true}) {
    for (bool ancestor : {false, true}) {
      const auto lines = drawn_scaled(batched, ancestor);
      CHECK(lines.size() == 2);
      if (lines.size() != 2)
        continue;
      // The box doubled; pinned type and its row height follow it.
      CHECK_APPROX(lines[0].rect.height, 40.f);
      CHECK_APPROX(lines[1].rect.y - lines[0].rect.y, 50.f);
    }
    const auto flat = drawn_text(batched, box("Ag"));
    CHECK(flat.size() == 1);
    if (!flat.empty())
      CHECK_APPROX(flat[0].rect.height, 20.f);
  }
}

TEST(the_auto_fit_floor_follows_the_zoom_only_when_asked) {
  ui_test::ImmTestHarness h;
  install_face(h);
  auto *fonts = h.render_font();
  auto &theme = ThemeDefaults::get().theme;
  const Theme old = theme;
  const auto fitted = [&] {
    // Far too small for the text, so auto-fit sits on its floor.
    return position_text_ex(*fonts, "a long label that cannot fit",
                            RectangleType{0, 0, 60, 20}, TextAlignment::Left,
                            Vector2Type{0, 0})
        .rect.height;
  };
  theme.min_font_size = 0.f;
  theme.min_font_scales_with_ui_scale = false;
  theme.ui_scale = 2.f;
  CHECK_APPROX(fitted(), MIN_FONT_SIZE); // default pixels don't move
  theme.min_font_scales_with_ui_scale = true;
  theme.text_scale = 1.f;
  CHECK_APPROX(fitted(), MIN_FONT_SIZE * 2.f);
  theme.min_font_size = 10.f;
  CHECK_APPROX(fitted(), 20.f);
  theme.text_scale = 1.5f;
  CHECK_APPROX(fitted(), 30.f);
  theme.min_font_scales_with_ui_scale = false;
  CHECK_APPROX(fitted(), 10.f);
  theme = old;
}

TEST(auto_fit_sees_em_tracking_at_the_size_it_tries) {
  ui_test::ImmTestHarness h;
  install_face(h);
  auto *fonts = h.render_font();
  const auto fitted = [&](TextAdvance advance) {
    return position_text_ex(*fonts, "ABCDEFGHIJ", RectangleType{0, 0, 200, 200},
                            TextAlignment::Left, Vector2Type{0, 0}, 0.f, 0.f,
                            TextOverflow::Clip, false, 0.f, {}, advance)
        .rect.height;
  };
  const float plain = fitted({});
  const float loose = fitted(TextAdvance{0.2f, false});
  CHECK(plain > 20.f);
  // 0.2em a gap is real width, so the fit has to come down for it.
  CHECK(loose < plain * 0.85f);
}

int main() { return ui_test::run_registered_tests("text advance"); }
