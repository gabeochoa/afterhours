#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <filesystem>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
ComponentConfig text(float x, float y, float w, const std::string &label,
                     Color color, float size = 17.f) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(28)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(label)
      .with_font_size(pixels(size))
      .with_text_inset(0.f)
      .with_alignment(TextAlignment::Left)
      .with_custom_text_color(color);
}

ComponentConfig panel(float x, float y, float w, float h, Color color) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_custom_background(color)
      .with_corner_radius(12.f);
}
} // namespace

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
    div(h.context(), mk(h.root(), 0),
        panel(28, 28, 704, 384, Color{20, 26, 37, 255}));
    div(h.context(), mk(h.root(), 1),
        panel(48, 48, 168, 344, Color{27, 33, 45, 255}));
    div(h.context(), mk(h.root(), 2),
        text(68, 66, 130, "Changed files", Color{226, 232, 240, 255}, 18));
    div(h.context(), mk(h.root(), 3),
        text(68, 112, 130, "context.h", Color{148, 163, 184, 255}));
    div(h.context(), mk(h.root(), 4),
        text(68, 146, 130, "focus.h", Color{94, 234, 212, 255}));
    div(h.context(), mk(h.root(), 5),
        text(68, 180, 130, "systems.h", Color{148, 163, 184, 255}));

    auto region = div(h.context(), mk(h.root(), 6),
                      panel(240, 48, 472, 344, Color{17, 22, 32, 255}));
    bind_semantic_focus_region(
        region.ent(), {.scope = "repo-a/document-7", .region = "code"});
    div(h.context(), mk(h.root(), 7),
        text(264, 66, 300, "src/ui/focus.h", Color{226, 232, 240, 255}, 19));
    div(h.context(), mk(h.root(), 8),
        text(620, 68, 70, "+31  -6", Color{94, 234, 212, 255}, 15));
    div(h.context(), mk(h.root(), 9),
        text(264, 116, 400, "  if (!state.pending) return;",
             Color{203, 213, 225, 255}, 16));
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
    div(h.context(), mk(h.root(), 12),
        text(264, 232, 420, "  resolve_semantic_focus();",
             Color{134, 239, 172, 255}, 16));
    div(h.context(), mk(h.root(), 13),
        text(264, 266, 420, "  compute_visual_focus();",
             Color{203, 213, 225, 255}, 16));
    div(h.context(), mk(h.root(), 14),
        text(264, 344, 430, "Picker closed - focus returned to rebuilt hunk",
             Color{148, 163, 184, 255}, 15));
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
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-082.png"));
  CHECK(std::filesystem::exists("/tmp/fh-082.png"));
  img.data = nullptr;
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
