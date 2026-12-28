// Display-type text effects on the recording backend: measurement, layer
// order and renderer agreement.
//
// The none backend has no glyphs and no GPU, so none of this proves a blur
// blurred anything. It proves the part that has to agree everywhere -- the
// squeezed advance layout, wrapping, alignment, selection and both
// renderers all use, plus which layers paint where. The pixels are
// text_effects_pixel_test (raylib) and sokol_text_effects_pixel_test.
#define AFTERHOURS_DEBUG_TEXT_OVERFLOW 1
#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/measure_config.h>
#include <afterhours/src/plugins/ui/text_effects.h>

#include <cmath>
#include <limits>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

ComponentConfig positioned(float x, float y, float w, float h) {
  return ComponentConfig{}.with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y).with_corner_radius(0)
      .with_skip_grid_snap(true).with_transparent_bg();
}

bool is_text_op(const std::string &op) {
  return op == "text" || op.rfind("text_", 0) == 0;
}

struct Drawn {
  std::vector<DrawCall> layers;
  std::vector<DrawCall> red;
  RectangleType box{};
  bool truncated = false;
  std::vector<DrawCall> op(const char *name) const {
    std::vector<DrawCall> out;
    for (const auto &c : layers)
      if (c.op == name)
        out.push_back(c);
    return out;
  }
};

Drawn run(bool batched, ComponentConfig config) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0), config);
  if (batched)
    h.render_batched();
  else
    h.render();
  Drawn out;
  for (const auto &c : draw_calls()) {
    if (is_text_op(c.op))
      out.layers.push_back(c);
    if ((c.op == "rectangle" || c.op == "rectangle_rounded") &&
        c.color.r == 255 && c.color.g == 50 && c.color.b == 50)
      out.red.push_back(c);
  }
  out.box = box.ent().get<UIComponent>().rect();
  out.truncated = box.ent().get<HasLabel>().truncated;
  return out;
}

// The two renderers paint the same layers in the same places, or the same
// screen changes when an app flips use_batched.
Drawn check_parity(ComponentConfig config) {
  Drawn imm = run(false, config);
  Drawn bat = run(true, config);
  CHECK(imm.layers.size() == bat.layers.size());
  CHECK(imm.truncated == bat.truncated);
  CHECK(imm.red.size() == bat.red.size());
  for (size_t i = 0; i < std::min(imm.layers.size(), bat.layers.size()); ++i) {
    CHECK(imm.layers[i].op == bat.layers[i].op);
    CHECK(imm.layers[i].text == bat.layers[i].text);
    CHECK_APPROX(imm.layers[i].rect.x, bat.layers[i].rect.x);
    CHECK_APPROX(imm.layers[i].rect.y, bat.layers[i].rect.y);
    CHECK_APPROX(imm.layers[i].rect.width, bat.layers[i].rect.width);
    CHECK_APPROX(imm.layers[i].rect.height, bat.layers[i].rect.height);
    CHECK(imm.layers[i].color.r == bat.layers[i].color.r &&
          imm.layers[i].color.g == bat.layers[i].color.g &&
          imm.layers[i].color.b == bat.layers[i].color.b &&
          imm.layers[i].color.a == bat.layers[i].color.a);
  }
  return imm;
}

TextEffects squeezed(float scale = 0.84f) {
  return TextEffects{}.with_horizontal_scale(scale);
}

} // namespace

TEST(blur_alpha_spreads_an_impulse_symmetrically) {
  std::vector<unsigned char> impulse(25, 0);
  impulse[12] = 255;
  const auto out = text_effect::blur_alpha(impulse, 5, 5, 2.f, 6);
  CHECK(out.size() == 17u * 17u);
  const auto at = [&](int x, int y) { return out[size_t(y) * 17 + x]; };
  CHECK(at(8, 8) > 0 && at(8, 8) < 255);       // the peak came down
  CHECK(at(11, 8) > 0);                          // and the ink moved out
  CHECK(at(5, 8) == at(11, 8));                  // symmetric in x
  CHECK(at(8, 5) == at(8, 11));                  // and in y
  CHECK(at(8, 8) > at(10, 8) && at(10, 8) > at(13, 8));
  float mass = 0.f;
  for (unsigned char v : out)
    mass += v;
  // A Gaussian moves alpha around; it doesn't invent or lose much of it.
  CHECK(mass > 200.f && mass < 290.f);
  // A wider sigma reaches further and peaks lower.
  const auto wide = text_effect::blur_alpha(impulse, 5, 5, 5.f, 15);
  CHECK(wide[size_t(17) * 35 + 17] < at(8, 8));
  // No blur is a padded copy, and nonsense in is nothing out.
  const auto copy = text_effect::blur_alpha(impulse, 5, 5, 0.f, 2);
  CHECK(copy.size() == 81u && copy[40] == 255);
  CHECK(text_effect::blur_alpha(impulse, 4, 5, 2.f, 2).empty());
  CHECK(text_effect::blur_alpha(impulse, 5, 5, 2.f, -1).empty());
}

TEST(effect_config_sanitises_what_it_will_use) {
  CHECK_APPROX(TextEffects{}.with_horizontal_scale(0.f).scale_x(), 1.f);
  CHECK_APPROX(TextEffects{}.with_horizontal_scale(-2.f).scale_x(), 1.f);
  CHECK_APPROX(TextEffects{}
                   .with_horizontal_scale(std::numeric_limits<float>::quiet_NaN())
                   .scale_x(),
               1.f);
  CHECK_APPROX(TextEffects{}.with_horizontal_scale(0.84f).scale_x(), 0.84f);
  CHECK(TextShadow::blurred(Color{0, 0, 0, 255}, -3.f).blur_sigma() == 0.f);
  CHECK(TextShadow::soft().blur_sigma() > 0.f);
  CHECK(TextShadow::hard().blur_sigma() == 0.f);
  CHECK(!TextEffects{}.any());
  CHECK(!TextEffects{}.with_shadow(TextShadow::hard()).needs_raster());
  CHECK(TextEffects{}.with_shadow(TextShadow::soft()).needs_raster());
  // Transparent decoration isn't decoration.
  CHECK(!TextEffects{}
             .with_gradient(Color{255, 0, 0, 0}, Color{0, 0, 255, 0})
             .has_gradient());

  const TextGradient g{Color{255, 0, 0, 255}, Color{0, 0, 255, 255}, true};
  CHECK(g.at(0.f).r == 255 && g.at(1.f).b == 255);
  CHECK(g.slice(0.5f, 1.f).from.r == g.at(0.5f).r);
  const TextGradient vertical{g.from, g.to, false};
  CHECK(vertical.slice(0.5f, 1.f).from.r == 255); // runs don't cut a vertical

  const auto extent = TextEffects{}
                          .with_shadow(TextShadow::blurred(Color{0, 0, 0, 200}, 6.f, 4.f, 2.f))
                          .with_chromatic(Color{0, 255, 255, 200}, Color{255, 0, 0, 200}, 3.f)
                          .paint_extent(TextStroke::with_color(Color{0, 0, 0, 255}, 2.f));
  CHECK_APPROX(extent.left, 14.f);   // 3 sigma less the offset it moved right
  CHECK_APPROX(extent.right, 22.f);
  CHECK_APPROX(extent.top, 16.f);
  CHECK_APPROX(extent.bottom, 20.f);
}

TEST(the_squeeze_is_measurement_everywhere) {
  // The stub measures half the font size per character, so ISLANDS at 40px
  // is 140px and the mock's 84% makes it 117.6.
  const float want = 140.f * 0.84f;
  ComponentConfig config = positioned(10, 10, 0, 40)
                               .with_label("ISLANDS")
                               .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                               .with_text_effects(squeezed());
  config.with_size(ComponentSize{Size{Dim::Text}, pixels(40)});
  Drawn out = check_parity(config);
  CHECK_APPROX(out.box.width, want);
  CHECK(out.layers.size() == 1);
  if (!out.layers.empty()) {
    CHECK_APPROX(out.layers[0].rect.width, want);
    CHECK_APPROX(out.layers[0].rect.x, 10.f);
  }
  CHECK(!out.truncated && out.red.empty());

  ImmTestHarness h;
  h.render_font();
  CHECK_APPROX(measure_config(config, 500.f).size.x, want);
  CHECK_APPROX(measure_text_line("ISLANDS", UIComponent::DEFAULT_FONT, 40.f, 1.f,
                                 squeezed())
                   .x,
               want);
  CHECK(measure_text_wrapped("aaaa bbbb", 80.f, UIComponent::DEFAULT_FONT, 20.f)
            .line_count == 2);
  CHECK(measure_text_wrapped("aaaa bbbb", 80.f, UIComponent::DEFAULT_FONT, 20.f,
                             1.f, squeezed(0.8f))
            .line_count == 1);
}

TEST(alignment_centres_the_squeezed_advance) {
  for (TextAlignment align :
       {TextAlignment::Left, TextAlignment::Center, TextAlignment::Right}) {
    Drawn out = check_parity(positioned(10, 10, 500, 40)
                                 .with_label("ISLANDS")
                                 .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                                 .with_alignment(align)
                                 .with_text_inset(10.f, 0.f)
                                 .with_text_effects(squeezed()));
    CHECK(out.layers.size() == 1);
    if (out.layers.empty())
      continue;
    const float w = 140.f * 0.84f;
    const float want = align == TextAlignment::Left
                           ? 20.f
                           : align == TextAlignment::Center
                                 ? 20.f + (480.f - w) / 2.f
                                 : 500.f - w;
    CHECK_APPROX(out.layers[0].rect.x, want);
  }
}

TEST(wrapping_ellipsis_and_overflow_see_the_squeeze) {
  const auto wrapping = [](TextEffects effects) {
    return positioned(10, 10, 80, 60)
        .with_label("aaaa bbbb")
        .with_font(UIComponent::DEFAULT_FONT, pixels(20))
        .with_text_overflow(TextOverflow::Wrap)
        .with_text_effects(effects);
  };
  CHECK(check_parity(wrapping({})).layers.size() == 2);
  Drawn one = check_parity(wrapping(squeezed(0.8f)));
  CHECK(one.layers.size() == 1);
  // The wrap cache is keyed on the squeeze, so going back still wraps.
  CHECK(check_parity(wrapping({})).layers.size() == 2);

  const auto ellipsised = [](TextEffects effects) {
    return positioned(10, 10, 80, 30)
        .with_label("abcdefghijklmnop")
        .with_font(UIComponent::DEFAULT_FONT, pixels(20))
        .with_text_overflow(TextOverflow::Ellipsis)
        .with_text_effects(effects);
  };
  Drawn plain = check_parity(ellipsised({}));
  Drawn tight = check_parity(ellipsised(squeezed(0.5f)));
  CHECK(plain.layers.size() == 1 && tight.layers.size() == 1);
  if (!plain.layers.empty() && !tight.layers.empty()) {
    CHECK(tight.layers[0].text.size() > plain.layers[0].text.size());
    CHECK(tight.layers[0].rect.width <= 80.5f);
  }

  const auto clipped = [](TextEffects effects) {
    return positioned(10, 10, 120, 40)
        .with_label("ISLANDS")
        .with_font(UIComponent::DEFAULT_FONT, pixels(40))
        .with_text_effects(effects);
  };
  CHECK(!check_parity(clipped({})).red.empty());
  Drawn fits = check_parity(clipped(squeezed()));
  CHECK(fits.red.empty() && !fits.truncated);
  // Stretching is the same measurement in the other direction.
  CHECK(!check_parity(clipped(squeezed(1.4f))).red.empty());
}

TEST(autofit_sizes_against_the_squeezed_advance) {
  const auto badge = [](TextEffects effects) {
    return positioned(10, 10, 100, 60)
        .with_label("ISLANDS FOREVER")
        .with_autofit()
        .with_text_effects(effects);
  };
  Drawn plain = check_parity(badge({}));
  Drawn tight = check_parity(badge(squeezed(0.6f)));
  CHECK(plain.layers.size() == 1 && tight.layers.size() == 1);
  if (!plain.layers.empty() && !tight.layers.empty())
    CHECK(tight.layers[0].rect.height > plain.layers[0].rect.height);
}

TEST(layers_paint_in_order_at_their_offsets) {
  const TextEffects effects =
      squeezed()
          .with_shadow(TextShadow::blurred(Color{20, 30, 90, 200}, 6.f, 4.f, 3.f))
          .with_chromatic(Color{0, 230, 255, 190}, Color{255, 40, 90, 190}, 3.f, 1.f)
          .with_gradient(Color{255, 200, 80, 255}, Color{180, 40, 200, 255});
  Drawn out = check_parity(positioned(40, 40, 500, 80)
                               .with_label("FLIGHT")
                               .with_font(UIComponent::DEFAULT_FONT, pixels(60))
                               .with_text_stroke(Color{10, 10, 20, 255}, 2.f)
                               .with_text_effects(effects));
  const char *want[] = {"text_shadow_blur", "text_chromatic", "text_chromatic",
                        "text_stroke", "text_gradient_h"};
  CHECK(out.layers.size() == 5);
  if (out.layers.size() != 5)
    return;
  for (size_t i = 0; i < 5; ++i)
    CHECK(out.layers[i].op == want[i]);
  const RectangleType fill = out.layers[4].rect;
  CHECK_APPROX(fill.width, 180.f * 0.84f);
  CHECK(out.layers[4].color.r == 255 && out.layers[4].color.g == 200);
  // The blur paints three sigma past the text, squeezed with everything else.
  CHECK_APPROX(out.layers[0].rect.x, fill.x + 4.f - 18.f * 0.84f);
  CHECK_APPROX(out.layers[0].rect.y, fill.y + 3.f - 18.f);
  CHECK_APPROX(out.layers[0].rect.width, (180.f + 36.f) * 0.84f);
  CHECK_APPROX(out.layers[1].rect.x, fill.x - 3.f);
  CHECK_APPROX(out.layers[2].rect.x, fill.x + 3.f);
  CHECK_APPROX(out.layers[1].rect.y, fill.y - 1.f);
  CHECK(out.layers[1].color.g == 230 && out.layers[2].color.r == 255);
  // Decoration doesn't move the box or trip the indicator.
  CHECK_APPROX(out.box.width, 500.f);
  CHECK(out.red.empty());
}

TEST(a_gradient_stays_continuous_across_styled_runs) {
  const TextEffects effects =
      TextEffects{}.with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255});
  Drawn out = check_parity(
      positioned(10, 10, 400, 60)
          .with_styled_label({TextSpan{"AB", Color{255, 255, 255, 255}},
                              TextSpan{"CD", Color{200, 200, 200, 255}}})
          .with_font(UIComponent::DEFAULT_FONT, pixels(40))
          .with_text_effects(effects));
  CHECK(out.layers.size() == 2);
  if (out.layers.size() == 2) {
    CHECK(out.layers[0].color.r == 255 && out.layers[0].color.b == 0);
    // The second run starts halfway along the line, so its first stop is
    // the midpoint rather than red again.
    CHECK(std::abs(int(out.layers[1].color.r) - 128) <= 1);
    CHECK(std::abs(int(out.layers[1].color.b) - 128) <= 1);
    CHECK_APPROX(out.layers[1].rect.x,
                 out.layers[0].rect.x + out.layers[0].rect.width);
  }
  // Vertical is its own op, and runs don't cut it.
  Drawn vertical = check_parity(
      positioned(10, 10, 400, 60)
          .with_label("FLIGHT")
          .with_font(UIComponent::DEFAULT_FONT, pixels(40))
          .with_text_effects(TextEffects{}.with_gradient(
              Color{255, 0, 0, 255}, Color{0, 0, 255, 255}, false)));
  CHECK(vertical.layers.size() == 1 &&
        vertical.layers[0].op == "text_gradient_v");
}

TEST(shadows_compose_with_the_older_call) {
  // A hard shadow alone keeps the direct text draw it always had.
  Drawn hard = check_parity(positioned(10, 10, 400, 60)
                                .with_label("FLIGHT")
                                .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                                .with_hard_text_shadow(3.f, 3.f));
  CHECK(hard.layers.size() == 2 && hard.layers[0].op == "text");
  // Soft now means blurred.
  Drawn soft = check_parity(positioned(10, 10, 400, 60)
                                .with_label("FLIGHT")
                                .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                                .with_soft_text_shadow());
  CHECK(soft.op("text_shadow_blur").size() == 1);
  // The older shadow still counts beside a squeeze, and a shadow inside
  // the effects wins when both are set.
  Drawn both = check_parity(positioned(10, 10, 400, 60)
                                .with_label("FLIGHT")
                                .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                                .with_text_shadow(Color{9, 9, 9, 200}, 5.f, 5.f)
                                .with_text_effects(squeezed(0.5f)));
  CHECK(both.op("text_shadow").size() == 1);
  CHECK_APPROX(both.layers.back().rect.width, 60.f);
  Drawn winner = check_parity(
      positioned(10, 10, 400, 60)
          .with_label("FLIGHT")
          .with_font(UIComponent::DEFAULT_FONT, pixels(40))
          .with_text_shadow(Color{9, 9, 9, 200}, 5.f, 5.f)
          .with_text_effects(TextEffects{}.with_shadow(TextShadow::blurred(
              Color{200, 0, 0, 200}, 4.f))));
  CHECK(winner.op("text_shadow").empty());
  CHECK(winner.op("text_shadow_blur").size() == 1 &&
        winner.op("text_shadow_blur")[0].color.r == 200);
}

TEST(opacity_reaches_every_layer) {
  Drawn out = check_parity(
      positioned(40, 40, 400, 80)
          .with_label("FLIGHT")
          .with_font(UIComponent::DEFAULT_FONT, pixels(40))
          .with_custom_text_color(Color{255, 255, 255, 255})
          .with_opacity(0.5f)
          .with_text_effects(
              TextEffects{}
                  .with_shadow(TextShadow::blurred(Color{0, 0, 0, 200}, 6.f))
                  .with_chromatic(Color{0, 255, 255, 200},
                                  Color{255, 0, 0, 200}, 2.f)
                  .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255})));
  CHECK(out.layers.size() == 4);
  for (const auto &layer : out.layers)
    CHECK(layer.color.a <= 128);
}

TEST(the_label_clip_grows_by_what_the_decoration_paints) {
  const auto collect = [](bool ancestor) {
    ImmTestHarness h;
    Entity *parent = &h.root();
    if (ancestor)
      parent = &div(h.context(), mk(h.root(), 9),
                    positioned(0, 0, 200, 200).with_overflow(Overflow::Hidden))
                    .ent();
    auto box = div(h.context(), mk(*parent, 0),
                   positioned(40, 40, 300, 60)
                       .with_label("FLIGHT")
                       .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                       .with_text_effects(TextEffects{}.with_shadow(
                           TextShadow::blurred(Color{0, 0, 0, 200}, 6.f))));
    h.layout_only();
    auto &fonts = *h.render_font();
    Arena arena(Arena::DEFAULT_CAPACITY);
    RenderCommandBuffer buffer(arena);
    RenderBatched<TestInputAction> renderer;
    renderer.collect(buffer, h.context(), fonts, box.ent(), 1000);
    std::vector<RenderPrimitive> cmds(buffer.commands().begin(),
                                      buffer.commands().end());
    return std::pair{cmds, box.id()};
  };
  // The scissor in force for the text itself: collect() opens an ancestor
  // clip before the label opens its own.
  const auto first_scissor = [](const std::vector<RenderPrimitive> &cmds,
                                EntityID id) {
    std::optional<decltype(cmds[0].data.scissor)> found;
    for (const auto &c : cmds) {
      if (c.entity_id != id)
        continue;
      if (c.type == RenderPrimitiveType::Text)
        break;
      if (c.type == RenderPrimitiveType::ScissorStart)
        found = c.data.scissor;
    }
    return found;
  };
  const auto [cmds, id] = collect(false);
  const auto grown = first_scissor(cmds, id);
  CHECK(grown.has_value());
  if (grown) // three sigma on every side, or the blur is sliced off
    CHECK(grown->x == 22 && grown->y == 22 && grown->width == 336 &&
          grown->height == 96);

  const auto [clipped, clipped_id] = collect(true);
  const auto ancestor = first_scissor(clipped, clipped_id);
  CHECK(ancestor.has_value());
  if (ancestor) // grown, then still cut to the hidden ancestor
    CHECK(ancestor->x == 22 && ancestor->x + ancestor->width == 200);
}

TEST(selection_hit_testing_uses_the_squeezed_advance) {
  ImmTestHarness h;
  EntityHelper::registerSingleton<UIContext<TestInputAction>>(
      h.context_entity());
  auto &ctx = h.context();
  auto result = div(ctx, mk(h.root(), 0),
                    positioned(0, 0, 400, 60)
                        .with_label("alpha beta gamma delta")
                        .with_font(UIComponent::DEFAULT_FONT, pixels(20))
                        .with_alignment(TextAlignment::Left)
                        .with_selectable_text()
                        .with_text_effects(squeezed(0.5f)));
  Entity &ent = result.ent();
  h.layout_only();
  ResolveHitTarget<TestInputAction> hit;
  HandleSelectableText<TestInputAction> sel;
  const auto frame = [&](float mx, bool down, bool just_pressed) {
    ctx.mouse.pos = {mx, 30.f};
    ctx.mouse.left_down = down;
    ctx.mouse.just_pressed = just_pressed;
    hit.once(0.f);
    sel.once(0.016f);
    sel.for_each_with(ent, ent.get<UIComponent>(),
                      ent.get<HasSelectableText>(), 0.f);
    if (!down)
      ctx.set_active(ctx.ROOT);
  };
  frame(1.f, true, true);
  // Ten squeezed cells is 50px. Unsqueezed hit testing would land on five.
  frame(51.f, true, false);
  CHECK(ctx.has_selection());
  CHECK(ctx.selection_range().end >= 9);
}

TEST(per_unit_motion_squeezes_and_keeps_one_gradient) {
  TextUnitMotion motion;
  motion.from_opacity = 1.f;
  motion.from_y = 0.f;
  Drawn out = run(true, positioned(10, 10, 400, 60)
                            .with_label("ABCD")
                            .with_font(UIComponent::DEFAULT_FONT, pixels(40))
                            .with_alignment(TextAlignment::Left)
                            .with_unit_motion(motion)
                            .with_text_effects(
                                squeezed(0.5f).with_gradient(
                                    Color{255, 0, 0, 255},
                                    Color{0, 0, 255, 255})));
  CHECK(out.layers.size() == 4);
  if (out.layers.size() == 4) {
    CHECK_APPROX(out.layers[0].rect.width, 10.f);
    CHECK_APPROX(out.layers[1].rect.x, out.layers[0].rect.x + 10.f);
    CHECK_APPROX(out.layers[3].rect.x, out.layers[0].rect.x + 30.f);
    // Each letter takes its quarter, rather than restarting at red.
    CHECK(out.layers[0].color.r == 255);
    CHECK(out.layers[2].color.r < 160 && out.layers[2].color.b > 90);
  }
}

TEST(effects_survive_overrides_and_clear_next_frame) {
  ComponentConfig base = positioned(0, 0, 100, 40).with_label("FLIGHT");
  ComponentConfig overrides;
  overrides.with_text_effects(squeezed(0.7f));
  const ComponentConfig merged = base.apply_overrides(overrides);
  CHECK(merged.text_effects_config.has_value());
  CHECK_APPROX(merged.text_effects().scale_x(), 0.7f);

  ImmTestHarness h;
  auto first = div(h.context(), mk(h.root(), 0),
                   positioned(0, 0, 400, 60)
                       .with_label("FLIGHT")
                       .with_text_effects(squeezed(0.5f)));
  h.layout_only();
  CHECK_APPROX(first.ent().get<HasLabel>().text_effects.scale_x(), 0.5f);
  h.begin_frame();
  auto second = div(h.context(), mk(h.root(), 0),
                    positioned(0, 0, 400, 60).with_label("FLIGHT"));
  h.layout_only();
  CHECK_APPROX(second.ent().get<HasLabel>().text_effects.scale_x(), 1.f);
}

TEST(a_multiline_block_squeezes_every_row_the_same_way) {
  Drawn out = check_parity(
      positioned(10, 10, 400, 204)
          .with_label("IS-\nLANDS")
          .with_font(UIComponent::DEFAULT_FONT, pixels(120))
          .with_line_height(pixels(102))
          .with_text_effects(squeezed()));
  CHECK(out.layers.size() == 2);
  if (out.layers.size() == 2) {
    CHECK_APPROX(out.layers[1].rect.width, 300.f * 0.84f);
    CHECK_APPROX(out.layers[1].rect.y - out.layers[0].rect.y, 102.f);
  }
  CHECK(out.red.empty());
}

int main() { return ui_test::run_registered_tests("text effects"); }
