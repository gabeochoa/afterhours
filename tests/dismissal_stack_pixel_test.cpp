#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/modal.h>
#include <afterhours/src/plugins/ui/menu.h>

#include <filesystem>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
ComponentConfig text(float x, float y, float w, const std::string &label,
                     Color color, float size = 18.f) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(28)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(label)
      .with_font_size(pixels(size))
      .with_text_inset(0.f)
      .with_custom_text_color(color)
      .with_render_layer(400);
}
} // namespace

TEST(stacked_layers_pixels) {
  ui_test::ImmTestHarness h;
  h.context().screen_width = 760;
  h.context().screen_height = 480;
  EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>()
      ->current_resolution = window_manager::Resolution{760, 480};
  if (!EntityHelper::has_singleton<modal::ModalRoot>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    modal::detail::init_singleton(e);
  }
  modal::detail::get_modal_root().modal_stack.clear();
  bool modal_open = true;
  bool menu_open = true;

  auto emit = [&] {
    auto panel = afterhours::modal(
        h.context(), mk(h.root(), 0), modal_open,
        ModalConfig{}
            .with_size(pixels(560), pixels(340))
            .with_title("Relink repository")
            .with_show_close_button(false)
            .with_backdrop_color(Color{4, 6, 10, 190}));
    div(h.context(), mk(panel.ent(), 0),
        text(28, 58, 480, "Reviews stay with the repository.",
             Color{148, 163, 184, 255}));
    const std::vector<MenuItem> items = {
        MenuItem{.label = "Open in Finder"},
        MenuItem{.label = "Copy path", .shortcut = "Cmd+C"},
        MenuItem::sep(),
        MenuItem{.label = "Remove from list"}};
    context_menu(h.context(), mk(panel.ent(), 1), items, Vector2Type{150, 190},
                 menu_open,
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(230), pixels(34)})
                     .with_font_size(pixels(17))
                     .with_background(Theme::Usage::Surface)
                     .with_border(Color{100, 116, 139, 255}, 1.f));

    auto holder = div(h.context(), mk(panel.ent(), 2),
                      ComponentConfig{}.with_size({pixels(0), pixels(0)}));
    auto picker = div(
        h.context(), mk(holder.ent(), 0),
        ComponentConfig{}
            .with_size({pixels(240), pixels(168)})
            .with_absolute_position(300, 92)
            .with_skip_grid_snap(true)
            .with_custom_background(Color{38, 48, 66, 255})
            .with_border(Color{94, 234, 212, 255}, 1.f)
            .with_corner_radius(10.f)
            .with_render_layer(390));
    h.context().push_dismissal_layer(holder.ent().id, picker.ent().id);
    div(h.context(), mk(picker.ent(), 0),
        text(18, 12, 200, "Branch picker", Color{226, 232, 240, 255}, 19));
    const char *branches[] = {"main", "floatinghotel/fh-106", "release/12-24"};
    for (int i = 0; i < 3; ++i)
      div(h.context(), mk(picker.ent(), 10 + i),
          text(18, 52.f + static_cast<float>(i) * 36.f, 210, branches[i],
               i == 1 ? Color{94, 234, 212, 255}
                      : Color{203, 213, 225, 255},
               17));
  };

  for (int i = 0; i < 2; ++i) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
  CHECK(h.context().dismissal_layers.size() == 3);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{17, 23, 34, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  int accent = 0;
  for (size_t o = 0; o + 3 < capture->pixels.size(); o += 4)
    if (capture->pixels[o] < 130 && capture->pixels[o + 1] > 180 &&
        capture->pixels[o + 2] > 160)
      ++accent;
  CHECK(accent > 100);
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-106.png"));
  CHECK(std::filesystem::exists("/tmp/fh-106.png"));
  img.data = nullptr;
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 760;
  config.height = 480;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("dismissal stack pixels");
  graphics::shutdown();
  return result;
}
