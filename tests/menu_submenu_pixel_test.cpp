// The submenu chain has to be pixels, not a list of entity ids. menu_test
// drives the behaviour; this takes the same driver to a menu at the right
// edge, renders it on headless raylib in both renderers, and writes the frame
// the PR shows so the picture can't drift from the assertions.

#include "menu_driver.h"

#include <afterhours/src/graphics.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using menu_test_driver::MenuDriver;
using ui_test::ImmTestHarness;

namespace {

const Color kDesk{92, 104, 114, 255};
const Color kPage{247, 244, 237, 255};
const Color kInk{38, 44, 54, 255};

void label(ImmTestHarness &h, int slot, const std::string &text, float x,
           float y, float size, Color color) {
  div(h.context(), mk(h.root(), slot),
      ComponentConfig{}
          .with_label(text)
          .with_size(ComponentSize{pixels(560.f), pixels(size + 10.f)})
          .with_absolute_position(x, y)
          .with_transparent_bg()
          .without_border()
          .with_alignment(TextAlignment::Left)
          .with_custom_text_color(color)
          .with_font_size(pixels(size))
          .with_skip_tabbing(true)
          .with_ignore_pointer_events()
          .with_debug_name("page_text_" + std::to_string(slot)));
}

void document(ImmTestHarness &h) {
  div(h.context(), mk(h.root(), 100),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(720.f), pixels(512.f)})
          .with_absolute_position(40.f, 48.f)
          .with_custom_background(kPage)
          .without_border()
          .disable_rounded_corners()
          .with_skip_tabbing(true)
          .with_ignore_pointer_events()
          .with_debug_name("page"));
  label(h, 101, "Chapter four", 76.f, 76.f, 32.f, kInk);
  label(h, 102, "The harbour had gone quiet by the time Mara", 76.f, 462.f,
        21.f, Color{74, 82, 94, 255});
  label(h, 103, "reached the end of the pier, and the only sound", 76.f,
        496.f, 21.f, Color{74, 82, 94, 255});
  label(h, 104, "left was rope knocking against a mast.", 76.f, 530.f, 21.f,
        Color{74, 82, 94, 255});
}

std::vector<MenuItem> export_tree() {
  MenuItem legacy{"Legacy", "", false, true};
  return {
      MenuItem{"Open", "Cmd+O", false, false},
      MenuItem::submenu(
          "Export",
          {MenuItem{"PDF", "", false, false},
           MenuItem::check("Word", true, "Cmd+E"),
           MenuItem::submenu("More formats",
                             {MenuItem{"Plain text", "", false, false},
                              MenuItem{"HTML", "", false, false},
                              MenuItem::submenu(
                                  "Archive",
                                  {MenuItem{"Zip", "", false, false},
                                   MenuItem{"Tar", "", false, false}}),
                              legacy}),
           MenuItem{"Print", "Cmd+P", false, false}}),
      MenuItem::submenu("Share", {MenuItem{"Copy link", "", false, false},
                                  MenuItem{"Mail", "", false, false}}),
      MenuItem::sep(),
      MenuItem{"Quit", "Cmd+Q", false, false},
  };
}

std::optional<RGBACapture> render(MenuDriver &d, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(kDesk);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        d.h.root(), d.ctx(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        d.h.root(), d.ctx(), fonts, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}

std::array<int, 3> pixel(const RGBACapture &cap, float x, float y) {
  const size_t at = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                     static_cast<size_t>(x)) *
                    4;
  return {cap.pixels[at], cap.pixels[at + 1], cap.pixels[at + 2]};
}

// Ink inside a box: pixels that aren't the row fill sampled just above it.
int ink(const RGBACapture &cap, RectangleType box, std::array<int, 3> fill) {
  int out = 0;
  for (int y = static_cast<int>(box.y) + 2;
       y < static_cast<int>(box.y + box.height) - 2; y++)
    for (int x = static_cast<int>(box.x) + 2;
         x < static_cast<int>(box.x + box.width) - 2; x++)
      if (pixel(cap, static_cast<float>(x), static_cast<float>(y)) != fill)
        out++;
  return out;
}

void check_chain(MenuDriver &d, const RGBACapture &cap) {
  const RectangleType top = d.rect("menu_list");
  const RectangleType first = d.rect("menu_submenu_1");
  const RectangleType second = d.rect("menu_submenu_2");
  fprintf(stderr,
          "        panels top %.0f,%.0f first %.0f,%.0f second %.0f,%.0f\n",
          top.x, top.y, first.x, first.y, second.x, second.y);
  // The chain keeps going left instead of zigzagging back over the top menu.
  CHECK(first.x < top.x);
  CHECK(second.x < first.x);
  CHECK(second.x >= 4.f);
  CHECK(top.x + top.width <= 800.f);

  // Panel faces are really painted over the page, and the parents that
  // opened them stay lit in the hover fill.
  const auto page = pixel(cap, 60.f, 430.f);
  const auto plain_row =
      pixel(cap, top.x + 8.f, d.rect("menu_item_0").y + 6.f);
  const auto open_row =
      pixel(cap, top.x + 8.f, d.rect("menu_item_1").y + 6.f);
  const auto deep_row =
      pixel(cap, second.x + 8.f, d.rect("menu_submenu_2_item_0").y + 6.f);
  CHECK(plain_row != page);
  CHECK(deep_row == plain_row);
  CHECK(open_row != plain_row);

  // Chevrons are drawn ink in their column, at the top and two levels down,
  // while a leaf's column stays empty.
  const auto chevron = d.rect("menu_submenu_2_chevron_2");
  CHECK(ink(cap, chevron, plain_row) > 20);
  const RectangleType leaf_column{chevron.x, d.rect("menu_submenu_2_item_0").y,
                                  chevron.width, chevron.height};
  CHECK(ink(cap, leaf_column, plain_row) == 0);
  // A check mark inside the first submenu, too.
  CHECK(ink(cap, d.rect("menu_submenu_1_mark_1"), plain_row) > 10);
}

} // namespace

TEST(submenu_chain_flips_left_at_the_right_edge) {
  MenuDriver d(export_tree(), {540.f, 112.f},
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(225), pixels(42)})
                   .with_background(Theme::Usage::Surface)
                   .with_text_color(Theme::Usage::Font)
                   .with_custom_hover_bg(Color{198, 218, 248, 255})
                   .with_border(Color{82, 92, 106, 255}, 1.f)
                   .with_font_size(pixels(20.f)));
  d.ctx().theme.surface = Color{253, 253, 251, 255};
  d.ctx().theme.font = kInk;
  d.ctx().theme.font_muted = Color{105, 114, 126, 255};
  d.backdrop = document;
  d.trigger = false; // a context menu, not a File dropdown at the far edge
  d.frame();

  // Driven, not staged: the keyboard walks in two levels and lands on HTML.
  d.down();
  d.right();
  d.down();
  d.down();
  d.right();
  d.down();
  CHECK(d.levels() == 3);
  CHECK(d.state().open_path == std::vector<int>({1, 2}));
  CHECK(d.ctx().visual_focus_id == d.built("menu_submenu_2_item_1")->id);

  auto cap = render(d, false);
  CHECK(cap.has_value());
  if (!cap)
    return;
  check_chain(d, *cap);

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  const std::filesystem::path out =
      "/tmp/wordproc-wp-p14-recursive-submenus.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 100);

  // The batched renderer paints the same chain. Accessories and panel layers
  // are the part that could quietly differ, so they get the same checks.
  d.frame();
  auto batched = render(d, true);
  CHECK(batched.has_value());
  if (batched)
    check_chain(d, *batched);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("menu submenu pixels");
  graphics::shutdown();
  return result;
}
