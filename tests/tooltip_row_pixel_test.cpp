#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/tooltip.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

TEST(row_tooltip_pixels) {
  ui_test::ImmTestHarness h;
  h.context().screen_width = 640;
  h.context().screen_height = 360;
  h.begin_frame();

  const std::string title =
      "src/plugins/ui/really/quite/long/parent/path/tooltip.h";
  auto row = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size({pixels(440), pixels(40)})
                     .with_absolute_position(84, 194)
                     .with_skip_grid_snap(true)
                     .with_custom_background(Color{43, 54, 74, 255})
                     .with_tooltip(title, 0.1f));
  auto label = div(h.context(), mk(row.ent(), 0),
                   ComponentConfig{}
                       .with_size({pixels(250), pixels(28)})
                       .with_absolute_position(16, 6)
                       .with_skip_grid_snap(true)
                       .with_transparent_bg()
                       .with_label(title)
                       .with_font_size(pixels(19))
                       .with_text_inset(0.f)
                       .with_text_overflow(TextOverflow::Ellipsis));
  h.layout_only();

  if (!EntityHelper::has_singleton<TooltipState>()) {
    auto &e = EntityHelper::createPermanentEntity();
    e.addComponent<TooltipState>();
    EntityHelper::registerSingleton<TooltipState>(e);
  }
  FontManager *fonts = EntityHelper::get_singleton_cmp<FontManager>();
  if (!fonts) {
    auto &e = EntityHelper::createPermanentEntity();
    fonts = &e.addComponent<FontManager>();
    fonts->load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fonts->load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(e);
  }

  graphics::begin_frame();
  graphics::clear_background(Color{13, 17, 23, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), *fonts, 0.f);
  CHECK(label.ent().get<HasLabel>().truncated);
  h.context().hot_id = row.ent().id;
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  update.for_each_with(h.context_entity(), h.context(), 1.f);
  auto *state = EntityHelper::get_singleton_cmp<TooltipState>();
  CHECK(state != nullptr && state->is_showing());
  RenderTooltip<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), h.context(), 0.f);
  graphics::end_frame();

  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  int tooltip_pixels = 0;
  for (int y = 240; y < capture->height; ++y)
    for (int x = 0; x < capture->width; ++x) {
      const size_t o = (static_cast<size_t>(y) * capture->width + x) * 4;
      if (capture->pixels[o] > 30 || capture->pixels[o + 1] > 36 ||
          capture->pixels[o + 2] > 46)
        ++tooltip_pixels;
    }
  CHECK(tooltip_pixels > 2000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 640;
  config.height = 360;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("tooltip row pixels");
  graphics::shutdown();
  return result;
}
