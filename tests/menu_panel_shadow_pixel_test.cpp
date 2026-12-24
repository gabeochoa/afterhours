// A HasShadow component is not yet a shadow. menu_test pins which entity
// carries one; this renders menus over a light page on headless raylib and
// reads the band beside each panel back, in both renderers, then writes the
// frame the PR shows so the picture cannot drift from the assertions.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/menu.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

const Color kDesk{92, 104, 114, 255};
const Color kPage{247, 244, 237, 255};
const Color kInk{38, 44, 54, 255};

ComponentConfig menu_config(bool shadow, float width = 380.f,
                            float row_h = 46.f) {
  ComponentConfig config = ComponentConfig{}
                               .with_size(ComponentSize{pixels(width),
                                                        pixels(row_h)})
                               .with_background(Theme::Usage::Surface)
                               .with_text_color(Theme::Usage::Font)
                               .with_border(Color{82, 92, 106, 255}, 1.f)
                               .with_font_size(pixels(23.f));
  if (shadow)
    config.with_hard_shadow(11.f, 13.f, Color{18, 24, 33, 175});
  return config;
}

void light_theme(ImmTestHarness &h) {
  h.context().theme.surface = Color{253, 253, 251, 255};
  h.context().theme.font = kInk;
  h.context().theme.font_muted = Color{105, 114, 126, 255};
}

void label(ImmTestHarness &h, int slot, const std::string &text, float x,
           float y, float size, Color color, float width = 620.f) {
  div(h.context(), mk(h.root(), slot),
      ComponentConfig{}
          .with_label(text)
          .with_size(ComponentSize{pixels(width), pixels(size + 10.f)})
          .with_absolute_position(x, y)
          .with_transparent_bg()
          .without_border()
          .with_alignment(TextAlignment::Left)
          .with_custom_text_color(color)
          .with_font_size(pixels(size))
          .with_skip_tabbing(true)
          .with_debug_name("page_text_" + std::to_string(slot)));
}

// The page the menu has to lift off, with enough document around the panel
// that a missing shadow reads as a flat paste rather than a dark corner.
void document(ImmTestHarness &h) {
  div(h.context(), mk(h.root(), 100),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(700.f), pixels(520.f)})
          .with_absolute_position(50.f, 40.f)
          .with_custom_background(kPage)
          .without_border()
          .disable_rounded_corners()
          .with_skip_tabbing(true)
          .with_debug_name("page"));
  label(h, 101, "Chapter four", 100.f, 74.f, 34.f, kInk);
  label(h, 102, "The harbour had gone quiet by the time Mara", 100.f, 132.f,
        22.f, Color{74, 82, 94, 255});
  label(h, 103, "reached the end of the pier, and the only", 100.f, 168.f, 22.f,
        Color{74, 82, 94, 255});
  label(h, 104, "sound left was rope knocking against a mast.", 100.f, 204.f,
        22.f, Color{74, 82, 94, 255});
  label(h, 105, "She read the letter once more, slowly,", 100.f, 468.f, 22.f,
        Color{74, 82, 94, 255});
  label(h, 106, "looking for the sentence she had missed.", 100.f, 504.f, 22.f,
        Color{74, 82, 94, 255});
}

std::optional<RGBACapture> render(ImmTestHarness &h, bool batched) {
  h.layout_only();
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(kDesk);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}

std::array<int, 3> pixel(const RGBACapture &cap, float x, float y) {
  const size_t at = (static_cast<size_t>(y) * static_cast<size_t>(cap.width) +
                     static_cast<size_t>(x)) *
                    4;
  return {cap.pixels[at], cap.pixels[at + 1], cap.pixels[at + 2]};
}

int brightness(const RGBACapture &cap, float x, float y) {
  const auto p = pixel(cap, x, y);
  return p[0] + p[1] + p[2];
}

std::vector<MenuItem> edit_items() {
  return {MenuItem{"Cut", "Cmd+X", false, false},
          MenuItem{"Copy", "Cmd+C", false, false},
          MenuItem{"Paste and match style", "Cmd+V", false, false},
          MenuItem::sep(),
          MenuItem::check("Spellcheck", true),
          MenuItem{"Look up \"harbour\"", "", false, false}};
}

// The band a panel shadow has to darken, and the places it must not touch.
// Text sits well away from these samples, so the page colour is the control.
void check_shadow_band(const RGBACapture &cap, RectangleType panel) {
  const int page = brightness(cap, 70.f, 545.f);
  const float right = panel.x + panel.width + 4.f;
  const float below = panel.y + panel.height + 5.f;
  fprintf(stderr,
          "        panel %.0f,%.0f %.0fx%.0f page=%d right=%d below=%d\n",
          panel.x, panel.y, panel.width, panel.height, page,
          brightness(cap, right, panel.y + panel.height * 0.5f),
          brightness(cap, panel.x + panel.width * 0.5f, below));
  // One continuous band down the side, sampled at row boundaries too: a
  // shadow carried by the rows would break at the separator.
  for (float y = panel.y + 18.f; y < panel.y + panel.height - 4.f; y += 11.f)
    CHECK(brightness(cap, right, y) < page - 150);
  CHECK(brightness(cap, panel.x + panel.width * 0.5f, below) < page - 150);
  CHECK(brightness(cap, panel.x + panel.width + 4.f, below) < page - 150);
  // The offset goes one way. Above and to the left the page is untouched,
  // and so is the page a little beyond the band.
  CHECK(brightness(cap, panel.x - 4.f, panel.y + panel.height * 0.5f) == page);
  CHECK(brightness(cap, panel.x + panel.width + 24.f,
                   panel.y + panel.height * 0.5f) == page);
}

} // namespace

TEST(context_menu_shadow_lifts_the_panel_off_the_page) {
  ImmTestHarness h;
  light_theme(h);
  bool open = true;
  auto frame = [&](bool shadow) {
    h.begin_frame();
    document(h);
    context_menu(h.context(), mk(h.root(), 0), edit_items(),
                 Vector2Type{205, 158}, open, menu_config(shadow));
  };

  frame(false);
  auto plain = render(h, false);
  UIComponent *list = h.find("menu_list");
  CHECK(plain.has_value());
  CHECK(list != nullptr);
  if (!plain || !list)
    return;
  const RectangleType panel = list->rect();
  // The control frame first: without the config the band is plain page, so
  // the dark band below is the shadow and not the document behind it.
  const int page = brightness(*plain, 70.f, 545.f);
  CHECK(brightness(*plain, panel.x + panel.width + 4.f,
                   panel.y + panel.height * 0.5f) == page);
  CHECK(brightness(*plain, panel.x + panel.width * 0.5f,
                   panel.y + panel.height + 5.f) == page);
  const auto interior =
      pixel(*plain, panel.x + panel.width - 14.f, panel.y + 7.f);

  frame(true);
  auto cap = render(h, false);
  CHECK(cap.has_value());
  if (!cap)
    return;
  check_shadow_band(*cap, panel);
  // The panel face itself doesn't change: the shadow goes behind it.
  CHECK(pixel(*cap, panel.x + panel.width - 14.f, panel.y + 7.f) == interior);

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  const std::filesystem::path out =
      "/tmp/wordproc-wp-fr10b-menu-panel-shadow.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 100);
}

TEST(batched_renderer_paints_the_menu_shadow_too) {
  ImmTestHarness h;
  light_theme(h);
  bool open = true;
  h.begin_frame();
  document(h);
  context_menu(h.context(), mk(h.root(), 0), edit_items(),
               Vector2Type{205, 158}, open, menu_config(true));
  auto cap = render(h, true);
  UIComponent *list = h.find("menu_list");
  CHECK(cap.has_value());
  CHECK(list != nullptr);
  if (cap && list)
    check_shadow_band(*cap, list->rect());
}

TEST(popover_shadow_paints_behind_its_panel) {
  ImmTestHarness h;
  light_theme(h);
  bool open = true;
  h.begin_frame();
  document(h);
  ComponentConfig config = menu_config(true, 300.f, 180.f);
  auto pop = popover(h.context(), mk(h.root(), 0),
                     RectangleType{230, 140, 140, 36}, open,
                     overlay::Placement::Below, config);
  CHECK(pop);
  if (pop)
    div(h.context(), mk(pop.ent(), 0),
        ComponentConfig{}
            .with_label("Spacing")
            .with_size(ComponentSize{pixels(260.f), pixels(40.f)})
            .with_transparent_bg()
            .without_border()
            .with_alignment(TextAlignment::Left)
            .with_custom_text_color(kInk)
            .with_font_size(pixels(23.f))
            .with_skip_tabbing(true));
  auto cap = render(h, false);
  UIComponent *panel = h.find("popover_panel");
  CHECK(cap.has_value());
  CHECK(panel != nullptr);
  if (cap && panel)
    check_shadow_band(*cap, panel->rect());
}

// A bounded menu becomes a scroll view, and a clip that ate the panel's own
// shadow would leave the longest menus flat.
TEST(scrolling_menu_keeps_its_shadow) {
  ImmTestHarness h;
  light_theme(h);
  bool open = true;
  std::vector<MenuItem> items;
  for (int i = 0; i < 40; i++)
    items.push_back(MenuItem{"Recent file " + std::to_string(i + 1), "",
                             false, false});
  h.begin_frame();
  document(h);
  context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{180, 70},
               open, menu_config(true, 320.f, 34.f));
  auto cap = render(h, false);
  UIComponent *list = h.find("menu_list");
  CHECK(cap.has_value());
  CHECK(list != nullptr);
  if (!cap || !list)
    return;
  CHECK(
      UICollectionHolder::getEntityForID(list->id)->has<HasScrollView>());
  const RectangleType panel = list->rect();
  const int page = brightness(*cap, 70.f, 545.f);
  for (float y = panel.y + 30.f; y < panel.y + panel.height - 10.f;
       y += 37.f)
    CHECK(brightness(*cap, panel.x + panel.width + 4.f, y) < page - 150);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result =
      ui_test::run_registered_tests("menu panel shadow pixels");
  graphics::shutdown();
  return result;
}
