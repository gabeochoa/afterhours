// The dash has to be pixels, not a debug name. menu_test pins that a mixed
// item builds a mark and reserves the column; this renders the menu on
// headless raylib and reads the mark column back, then writes the frame the
// PR shows so the picture cannot drift from the assertions.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/menu.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
// One pixel, as a comparable word.
std::uint32_t pixel(const RGBACapture &cap, float x, float y) {
  const int px = static_cast<int>(x);
  const int py = static_cast<int>(y);
  if (px < 0 || py < 0 || px >= cap.width || py >= cap.height) return 0;
  const size_t at = (static_cast<size_t>(py) * static_cast<size_t>(cap.width) +
                     static_cast<size_t>(px)) * 4;
  return (static_cast<std::uint32_t>(cap.pixels[at]) << 16) |
         (static_cast<std::uint32_t>(cap.pixels[at + 1]) << 8) |
         cap.pixels[at + 2];
}

// Ink in a row's mark column: pixels that are not the row's own background,
// sampled from just right of the column where nothing is drawn.
int mark_ink(const RGBACapture &cap, RectangleType row, float column) {
  const std::uint32_t bg = pixel(cap, row.x + column + 4.f, row.y + 4.f);
  int ink = 0;
  for (int y = static_cast<int>(row.y) + 2;
       y < static_cast<int>(row.y + row.height) - 2; y++)
    for (int x = static_cast<int>(row.x) + 2;
         x < static_cast<int>(row.x + column) - 2; x++)
      if (pixel(cap, static_cast<float>(x), static_cast<float>(y)) != bg)
        ink++;
  return ink;
}
} // namespace

TEST(mixed_mark_is_a_dash_between_check_and_radio) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  div(h.context(), mk(h.root(), 9),
      ComponentConfig{}
          .with_label("Format  -  selection disagrees with itself")
          .with_size(ComponentSize{pixels(620.f), pixels(36.f)})
          .with_absolute_position(90.f, 34.f)
          .with_transparent_bg()
          .without_border()
          .with_alignment(TextAlignment::Left)
          .with_custom_text_color(Color{235, 242, 252, 255})
          .with_font_size(pixels(26.f))
          .with_debug_name("shot_title"));

  const std::vector<MenuItem> items = {
      MenuItem::check("Bold everywhere", true, "Cmd+B"),
      MenuItem::mixed("Italic in part of the selection", "Cmd+I"),
      MenuItem::check("Underline nowhere", false, "Cmd+U"),
      MenuItem::sep(),
      MenuItem::radio("Align left", false),
      MenuItem::radio("Align centre", true),
      MenuItem::mixed("Spacing differs by paragraph"),
  };
  context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{90, 92}, open,
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(620), pixels(64)})
                   .with_font_size(pixels(25.f)));
  h.layout_only();

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());

  graphics::begin_frame();
  graphics::clear_background(Color{10, 14, 22, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();

  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  if (!cap) return;

  // Rows by item index: 0 check, 1 mixed, 2 unchecked, 5 radio, 6 mixed.
  std::vector<RectangleType> rows;
  for (const char *name : {"menu_item_0", "menu_item_1", "menu_item_2",
                           "menu_item_5", "menu_item_6"}) {
    auto *row = h.find(name);
    CHECK(row != nullptr);
    if (!row) return;
    rows.push_back(row->rect());
  }
  const float column = rows[0].height;
  const int check_ink = mark_ink(*cap, rows[0], column);
  const int mixed_ink = mark_ink(*cap, rows[1], column);
  const int unchecked_ink = mark_ink(*cap, rows[2], column);
  const int radio_ink = mark_ink(*cap, rows[3], column);
  fprintf(stderr, "        mark ink check=%d mixed=%d unchecked=%d radio=%d\n",
          check_ink, mixed_ink, unchecked_ink, radio_ink);

  CHECK(check_ink > 10);
  CHECK(radio_ink > 10);
  CHECK(mixed_ink > 10);
  CHECK(unchecked_ink == 0);
  // A dash, not a check that happens to be flat: one stroke is less ink than
  // two, and it sits on the row's centre line with clear row above it.
  CHECK(mixed_ink < check_ink);
  const RectangleType mixed = rows[1];
  const float cx = mixed.x + column * 0.5f;
  const float cy = mixed.y + mixed.height * 0.5f;
  CHECK(pixel(*cap, cx, cy) != pixel(*cap, cx, cy - mixed.height * 0.3f));
  CHECK(pixel(*cap, cx, cy - mixed.height * 0.3f) ==
        pixel(*cap, cx, cy + mixed.height * 0.3f));

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png) return;
  const std::filesystem::path out = "/tmp/wordproc-wp-g10b-mixed-menu-mark.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 100);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("menu mixed mark pixels");
  graphics::shutdown();
  return result;
}
