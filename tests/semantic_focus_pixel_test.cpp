#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

TEST(focus_ring_returns_to_the_rebuilt_hunk) {
  ui_test::ImmTestHarness h;
  h.context().screen_width = 760;
  h.context().screen_height = 440;
  h.context().theme.focus = Color{45, 212, 191, 255};
  h.context().theme.focus_ring_thickness = 3.f;
  h.context().theme.focus_ring_offset = 2.f;

  const SemanticFocusIdentity row_identity{
      .scope = "repo-a/document-7",
      .region = "code",
      .item = "src/ui/focus.h@hunk-3",
      .control = "expand-context"};
  const auto emit = [&](int row_slot) -> Entity & {
    auto region = div(h.context(), mk(h.root(), 6),
                      ComponentConfig{}
                          .with_size({pixels(472), pixels(344)})
                          .with_absolute_position(240, 48)
                          .with_skip_grid_snap(true)
                          .with_custom_background(Color{17, 22, 32, 255})
                          .with_corner_radius(12.f));
    bind_semantic_focus_region(
        region.ent(), {.scope = "repo-a/document-7", .region = "code"});
    auto row = button(
        h.context(), mk(h.root(), row_slot),
        ComponentConfig{}
            .with_size({pixels(424), pixels(46)})
            .with_absolute_position(264, 164)
            .with_skip_grid_snap(true)
            .with_custom_background(Color{30, 41, 59, 255})
            .with_corner_radius(8.f)
            .with_label("@@ -42,8 +42,11 @@    Expand context")
            .with_font_size(pixels(17))
            .with_text_inset(16.f)
            .with_alignment(TextAlignment::Left)
            .with_custom_text_color(Color{226, 232, 240, 255})
            .with_debug_name("expand-context"));
    bind_semantic_focus(row.ent(), row_identity);
    return row.ent();
  };

  h.begin_frame();
  Entity &old_row = emit(10);
  h.layout_only();
  h.context().set_focus(old_row.id);
  const FocusReturnToken token = h.context().capture_focus_return();
  const EntityID old_id = old_row.id;

  h.begin_frame();
  Entity &new_row = emit(11);
  h.layout_only();
  old_row.get<UIComponent>().was_rendered_to_screen = false;
  h.context().focus_id = h.context().ROOT;
  CHECK(new_row.id != old_id);
  CHECK(h.context().restore_focus(token));
  CHECK(h.context().resolve_semantic_focus() == SemanticFocusResult::Exact);
  CHECK(h.context().focus_id == new_row.id);
  ComputeVisualFocusId<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), h.context(), .016f);
  CHECK(h.context().visual_focus_id == new_row.id);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{13, 17, 23, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  const auto rect = new_row.get<UIComponent>().rect();
  int ring = 0;
  for (int y = static_cast<int>(rect.y) - 4;
       y < static_cast<int>(rect.y + rect.height) + 4; ++y)
    for (int x = static_cast<int>(rect.x) - 4;
         x < static_cast<int>(rect.x + rect.width) + 4; ++x) {
      const size_t o =
          (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) *
          4;
      if (capture->pixels[o] < 90 && capture->pixels[o + 1] > 170 &&
          capture->pixels[o + 2] > 150)
        ++ring;
    }
  CHECK(ring > 500);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 760;
  config.height = 440;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("semantic focus pixels");
  graphics::shutdown();
  return result;
}
