#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/menu.h>

#include <filesystem>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
ComponentConfig text(float x, float y, float w, const std::string &label,
                     Color color, float size = 18.f, int layer = 0) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(28)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(label)
      .with_font_size(pixels(size))
      .with_text_inset(0.f)
      .with_custom_text_color(color)
      .with_render_layer(layer);
}
} // namespace

TEST(menu_items_pixels) {
  ui_test::ImmTestHarness h;
  h.context().screen_width = 640;
  h.context().screen_height = 420;
  bool open = true;

  MenuItem custom;
  custom.label = "Recent: tooltip.h";
  custom.debug_name = "menu_recent";
  custom.height = 58.f;
  custom.render_row = [&](Entity &row, bool) {
    div(h.context(), mk(row, 0),
        text(16, 5, 220, "tooltip.h", Color{226, 232, 240, 255}, 18, 300));
    div(h.context(), mk(row, 1),
        text(16, 30, 250, "src/plugins/ui  -  edited 4m ago",
             Color{148, 163, 184, 255}, 14, 300));
  };
  MenuItem discard = MenuItem::destructive_item("Discard changes", "Cmd+D");
  discard.debug_name = "menu_discard";
  const std::vector<MenuItem> items = {
      MenuItem{.label = "Open", .shortcut = "Cmd+O"},
      MenuItem::check("Word wrap", true), custom, MenuItem::sep(), discard,
      MenuItem{.label = "Delete branch", .disabled = true}};

  auto emit = [&] {
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size({pixels(480), pixels(58)})
            .with_absolute_position(56, 36)
            .with_skip_grid_snap(true)
            .with_custom_background(Color{27, 33, 45, 255})
            .with_corner_radius(10.f));
    div(h.context(), mk(h.root(), 1),
        text(80, 50, 320, "src/plugins/ui/tooltip.h",
             Color{226, 232, 240, 255}, 19));
    div(h.context(), mk(h.root(), 2),
        text(452, 52, 80, "+31  -6", Color{94, 234, 212, 255}, 16));
    context_menu(h.context(), mk(h.root(), 3), items, Vector2Type{120, 112},
                 open,
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(300), pixels(38)})
                     .with_font_size(pixels(18))
                     .with_background(Theme::Usage::Surface)
                     .with_border(Color{100, 116, 139, 255}, 1.f));
  };
  for (int i = 0; i < 2; ++i) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
  CHECK(open);
  CHECK(h.find("menu_discard") != nullptr);
  CHECK(h.find("menu_recent") != nullptr);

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
  int red = 0;
  for (size_t o = 0; o + 3 < capture->pixels.size(); o += 4)
    if (capture->pixels[o] > 140 && capture->pixels[o + 1] < 110 &&
        capture->pixels[o + 2] < 130)
      ++red;
  CHECK(red > 80);
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-004.png"));
  CHECK(std::filesystem::exists("/tmp/fh-004.png"));
  img.data = nullptr;
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 640;
  config.height = 420;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("menu items pixels");
  graphics::shutdown();
  return result;
}
