#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
struct Screen {
  float volume = 0.65f;
  bool fullscreen = true;
  size_t language = 1;
  std::vector<std::string> languages{"English", "Español", "Français"};
  Entity *slider_ent = nullptr;
  Entity *checkbox_ent = nullptr;
  Entity *dropdown_ent = nullptr;
};

void emit(ImmTestHarness &h, Screen &s) {
  h.begin_frame();
  div(h.context(), mk(h.root(), 10),
      ComponentConfig{}.with_label("Settings").with_rect({80, 45, 300, 42})
          .with_debug_name("explicit_title"));
  s.slider_ent = &slider(
      h.context(), mk(h.root(), 0), s.volume,
      ComponentConfig{}.with_label("Volume")
          .with_margin(Margin::all(pixels(30)))
          .with_rect({80, 120, 420, 44})
          .with_debug_name("explicit_slider")).ent();
  s.checkbox_ent = &checkbox(
      h.context(), mk(h.root(), 1), s.fullscreen,
      ComponentConfig{}.with_label("Fullscreen")
          .with_rect({80, 195, 420, 44})
          .with_debug_name("explicit_checkbox")).ent();
  s.dropdown_ent = &dropdown(
      h.context(), mk(h.root(), 2), s.languages, s.language,
      ComponentConfig{}.with_label("Language")
          .with_rect({80, 270, 420, 44})
          .with_debug_name("explicit_dropdown")).ent();
  h.layout_only();
  auto &ctx = h.context();
  ctx.focus_order = ctx.build_tab_order();
  if (!ctx.focus_order.empty())
    ctx.try_to_grab(ctx.focus_order.front());
}

void check_rect(Entity *e, RectangleType want) {
  CHECK(e != nullptr);
  if (!e) return;
  const RectangleType got = e->get<UIComponent>().rect();

  CHECK_APPROX(got.x, want.x);
  CHECK_APPROX(got.y, want.y);
  CHECK_APPROX(got.width, want.width);
  CHECK_APPROX(got.height, want.height);
}

void render_frame(ImmTestHarness &h) {
  ComputeVisualFocusId<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), h.context(), 0.f);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{24, 27, 36, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
}
}

TEST(composite_controls_take_an_explicit_rect_directly) {
  ImmTestHarness h;
  Screen s;
  emit(h, s);
  check_rect(s.slider_ent, {80, 120, 420, 44});
  check_rect(s.checkbox_ent, {80, 195, 420, 44});
  check_rect(s.dropdown_ent, {80, 270, 420, 44});

  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 20),
                   ComponentConfig{}.with_rect({200, 100, 400, 200}));
  bool on = false;
  auto nested = checkbox(h.context(), mk(panel.ent(), 0), on,
                         ComponentConfig{}.with_label("Nested")
                             .with_rect({25, 30, 260, 40}));
  h.layout_only();
  check_rect(&nested.ent(), {225, 130, 260, 40});
}

TEST(initial_focus_ring_is_opt_in_not_a_forced_interaction) {
  ImmTestHarness h;
  Screen s;
  emit(h, s);
  auto &ctx = h.context();
  ComputeVisualFocusId<ui_test::TestInputAction> derive;

  CHECK(!ctx.has_interacted);
  derive.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.visual_focus_id == ctx.ROOT);

  ctx.show_initial_focus = true;
  derive.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.visual_focus_id != ctx.ROOT);
  CHECK(!ctx.has_interacted);

  ctx.set_focus(ctx.focus_id, FocusSource::Pointer);
  derive.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.has_interacted);
  CHECK(ctx.visual_focus_id == ctx.ROOT);
}

TEST(explicit_screen_renders_with_its_first_ring) {
  ImmTestHarness h;
  Screen s;
  h.context().show_initial_focus = true;
  for (int frame = 0; frame < 2; ++frame) {
    emit(h, s);
    render_frame(h);
  }
  CHECK(!h.context().has_interacted);
  CHECK(h.context().visual_focus_id != h.context().ROOT);
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (!shot) return;
  int ink = 0;
  for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
    if (shot->pixels[i] > 70 || shot->pixels[i + 1] > 70 ||
        shot->pixels[i + 2] > 90)
      ink++;
  CHECK(ink > 4000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("explicit rect controls");
  graphics::shutdown();
  return result;
}
