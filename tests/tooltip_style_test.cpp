#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/tooltip.h>

#include <cmath>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr Color CREAM{246, 236, 205, 255};
constexpr Color INK{42, 54, 44, 255};
constexpr Color RUST{178, 62, 48, 255};
constexpr Color BACKDROP{52, 66, 58, 255};

bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool near_color(Color a, Color b, int tol = 14) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}

Color pixel_at(const RGBACapture &cap, int x, int y) {
  const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                      static_cast<size_t>(x)) * 4;
  return Color{cap.pixels[off], cap.pixels[off + 1], cap.pixels[off + 2],
               cap.pixels[off + 3]};
}

TooltipStyle journal_style() {
  return {.corner_radius = 18.f,
          .background = CREAM,
          .text = INK,
          .border = RUST,
          .border_thickness = 3.f};
}

TooltipState &ensure_state() {
  if (!EntityHelper::has_singleton<TooltipState>()) {
    auto &e = EntityHelper::createPermanentEntity();
    e.addComponent<TooltipState>();
    EntityHelper::registerSingleton<TooltipState>(e);
  }
  auto &s = *EntityHelper::get_singleton_cmp<TooltipState>();
  s.hovered = -1;
  s.showing = -1;
  s.elapsed = 0.f;
  s.text.clear();
  s.style = {};
  return s;
}

FontManager &ensure_fonts() {
  if (!EntityHelper::has_singleton<FontManager>()) {
    auto &e = EntityHelper::createPermanentEntity();
    auto &fm = e.addComponent<FontManager>();
    fm.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fm.load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(e);
  }
  return *EntityHelper::get_singleton_cmp<FontManager>();
}

void show(ui_test::ImmTestHarness &h, EntityID id) {
  h.context().hot_id = id;
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  update.for_each_with(h.context_entity(), h.context(), 1.f);
}

} // namespace

TEST(empty_style_is_the_theme_exactly) {
  Theme theme;
  theme.corner_radius = 2.f;
  const RectangleType box{10, 10, 180, 48};
  const auto paint = ui::detail::resolve_tooltip_style({}, theme, box);
  CHECK(paint.roundness ==
        resolve_roundness(theme.corner_radius, theme.roundness, box));
  CHECK(paint.segments == theme.segments);
  CHECK(paint.corners == theme.rounded_corners);
  CHECK(same(paint.background, theme.raised_surface()));
  CHECK(same(paint.border, theme.subtle_border()));
  CHECK(same(paint.text, colors::auto_text_color(theme.raised_surface(),
                                                 theme.font, theme.darkfont)));
  CHECK(!paint.border_thickness.has_value());

  theme.corner_radius.reset();
  theme.roundness = 0.25f;
  CHECK(ui::detail::resolve_tooltip_style({}, theme, box).roundness == 0.25f);
  CHECK(ui::detail::resolve_tooltip_style({.corner_radius = 12.f}, theme, box)
            .roundness == resolve_roundness(12.f, 0.25f, box));
}

TEST(partial_style_leaves_the_rest_of_the_theme_alone) {
  Theme theme;
  const RectangleType box{0, 0, 180, 48};
  const auto paint =
      ui::detail::resolve_tooltip_style({.background = INK}, theme, box);
  CHECK(same(paint.background, INK));
  CHECK(same(paint.border, theme.subtle_border()));
  CHECK(paint.segments == theme.segments);
  CHECK(same(paint.text,
             colors::auto_text_color(INK, theme.font, theme.darkfont)));
  const auto full = ui::detail::resolve_tooltip_style(journal_style(), theme, box);
  CHECK(same(full.background, CREAM));
  CHECK(same(full.text, INK));
  CHECK(same(full.border, RUST));
  CHECK(full.border_thickness == 3.f);
}

TEST(style_reaches_state_refreshes_and_merges) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  auto emit = [&](std::optional<TooltipStyle> style) {
    h.begin_frame();
    ComponentConfig config = ComponentConfig{}
                                 .with_label("Aa")
                                 .with_size(ComponentSize{pixels(64), pixels(52)})
                                 .with_absolute_position(100, 100)
                                 .with_corner_radius(2.f)
                                 .with_tooltip("Language", 0.f);
    if (style)
      config.with_tooltip_style(*style);
    auto tab = button(h.context(), mk(h.root(), 0), config);
    h.layout_only();
    return tab;
  };
  auto tab = emit(journal_style());
  const EntityID id = tab.ent().id;
  show(h, id);
  CHECK(state.is_showing());
  CHECK(state.style.corner_radius == 18.f);
  CHECK(state.style.border_thickness == 3.f);

  auto plain = emit(std::nullopt);
  CHECK(plain.ent().id == id);
  CHECK(!plain.ent().get<HasTooltip>().style.corner_radius.has_value());

  const ComponentConfig base = ComponentConfig{}.with_tooltip("Language");
  const ComponentConfig merged = base.apply_overrides(
      ComponentConfig{}.with_tooltip_corner_radius(14.f));
  CHECK(merged.tooltip_text == "Language");
  CHECK(merged.tooltip_style.has_value());
  CHECK(merged.tooltip_style->corner_radius == 14.f);
}

TEST(default_and_overridden_tooltips_render_side_by_side) {
  ui_test::ImmTestHarness h;
  auto &state = ensure_state();
  FontManager &fonts = ensure_fonts();
  h.context().theme.corner_radius = 2.f;
  const Color theme_bg = h.context().theme.raised_surface();

  h.begin_frame();
  auto tab = [&](int i, float x, std::optional<TooltipStyle> style) {
    ComponentConfig c = ComponentConfig{}
                            .with_label("Aa")
                            .with_size(ComponentSize{pixels(72), pixels(56)})
                            .with_absolute_position(x, 150)
                            .with_corner_radius(2.f)
                            .with_tooltip("Language", 0.f)
                            .with_tooltip_font_size(pixels(22))
                            .with_tooltip_padding(14.f)
                            .with_tooltip_gap(10.f);
    if (style)
      c.with_tooltip_style(*style);
    return button(h.context(), mk(h.root(), i), c);
  };
  auto plain = tab(0, 150, std::nullopt);
  auto styled = tab(1, 520, journal_style());
  h.layout_only();

  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  // One tooltip shows at a time, so drive update+render once per tab.
  RenderTooltip<ui_test::TestInputAction> renderer;
  show(h, plain.ent().id);
  CHECK(state.is_showing());
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  show(h, styled.ent().id);
  CHECK(state.is_showing());
  renderer.for_each_with(h.context_entity(), h.context(), 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;

  const auto count = [&](int x0, int x1, Color want) {
    int n = 0;
    for (int y = 210; y < 320; ++y)
      for (int x = x0; x < x1; ++x)
        if (near_color(pixel_at(*capture, x, y), want, 10))
          ++n;
    return n;
  };
  CHECK(count(80, 380, theme_bg) > 800);
  CHECK(count(80, 380, CREAM) == 0);
  CHECK(count(420, 760, CREAM) > 800);
  CHECK(count(420, 760, RUST) > 100);
  CHECK(count(420, 760, theme_bg) == 0);

}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("tooltip style");
  graphics::shutdown();
  return result;
}
