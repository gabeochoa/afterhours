#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/tooltip.h>

#include <cstdio>
#include <filesystem>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {
const Color PANEL{27, 33, 45, 255};
const Color ROW{35, 43, 58, 255};
const Color TEXT{226, 232, 240, 255};
const Color DIM{148, 163, 184, 255};
const Color ACCENT{94, 234, 212, 255};

ComponentConfig box(float x, float y, float w, float h, Color bg) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_custom_background(bg)
      .with_corner_radius(8.f);
}

ComponentConfig text(float x, float y, float w, const std::string &label,
                     Color color = TEXT, float size = 19.f) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(28)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_label(label)
      .with_font_size(pixels(size))
      .with_text_inset(0.f)
      .with_custom_text_color(color);
}
} // namespace

TEST(row_tooltip_pixels) {
  ui_test::ImmTestHarness h;
  h.context().screen_width = 640;
  h.context().screen_height = 360;
  h.begin_frame();

  div(h.context(), mk(h.root(), 0), box(64, 42, 480, 218, PANEL));
  div(h.context(), mk(h.root(), 1), text(88, 58, 300, "Changed files", TEXT, 22));
  div(h.context(), mk(h.root(), 2), text(452, 60, 70, "3 files", DIM, 16));

  const char *names[] = {"src/ui/context.h", "tests/tooltip_truncated_test.cpp"};
  const char *counts[] = {"+42  -8", "+87  -3"};
  for (int i = 0; i < 2; ++i) {
    const float y = 98.f + static_cast<float>(i) * 48.f;
    div(h.context(), mk(h.root(), 10 + i), box(84, y, 440, 40, ROW));
    div(h.context(), mk(h.root(), 20 + i), text(100, y + 6, 300, names[i]));
    div(h.context(), mk(h.root(), 30 + i),
        text(440, y + 7, 80, counts[i], ACCENT, 16));
  }

  const std::string title =
      "src/plugins/ui/really/quite/long/parent/path/tooltip.h";
  auto row = div(h.context(), mk(h.root(), 40),
                 box(84, 194, 440, 40, Color{43, 54, 74, 255})
                     .with_tooltip(title, 0.1f));
  auto label = div(h.context(), mk(row.ent(), 0),
                   text(16, 6, 250, title)
                       .with_text_overflow(TextOverflow::Ellipsis));
  div(h.context(), mk(h.root(), 41), text(440, 201, 80, "+31  -6", ACCENT, 16));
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
  for (int y = 270; y < capture->height; ++y)
    for (int x = 0; x < capture->width; ++x) {
      const size_t o = (static_cast<size_t>(y) * capture->width + x) * 4;
      if (capture->pixels[o] > 30 || capture->pixels[o + 1] > 36 ||
          capture->pixels[o + 2] > 46)
        ++tooltip_pixels;
    }
  CHECK(tooltip_pixels > 2000);
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-144.png"));
  CHECK(std::filesystem::exists("/tmp/fh-144.png"));
  img.data = nullptr;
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
