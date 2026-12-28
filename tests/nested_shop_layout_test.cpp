// nested_shop_layout_test.cpp
//
// break-ross's shop through imm::, which no test reproduced before: the
// autolayout suite pins absolute subtrees built from raw UIComponents, but
// the tree that actually broke had a title, a column container and percent
// buttons built the way a game builds them. The scene is the catalog
// example's own header, so this file and the example can't drift apart.
//
// Set AH_SHOT_PATH (with AH_SHOT_WIDTH / AH_SHOT_HEIGHT) to also render the
// shop headless at that size and write a PNG there. Unset, nothing is
// written.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include "../examples/catalog/ui/nested_shop_layout/shop_scene.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

int shot_width = 1280;
int shot_height = 720;
const char *shot_path = nullptr;

// The harness registers an 800x600 root, context and resolution singleton.
// Component init resolves w1280/h720 offsets against that singleton while
// autolayout takes its resolution as an argument, so all three have to move
// together or the test measures a combination no app ever runs.
void use_resolution(ImmTestHarness &h, int width, int height) {
  h.context().screen_width = static_cast<float>(width);
  h.context().screen_height = static_cast<float>(height);
  auto &root = h.root().get<UIComponent>();
  root.set_desired_width(pixels(static_cast<float>(width)));
  root.set_desired_height(pixels(static_cast<float>(height)));
  if (auto *res = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>())
    res->current_resolution = {width, height};
}

bool inside(RectangleType inner, RectangleType outer) {
  return inner.x >= outer.x - 0.5f && inner.y >= outer.y - 0.5f &&
         inner.x + inner.width <= outer.x + outer.width + 0.5f &&
         inner.y + inner.height <= outer.y + outer.height + 0.5f;
}

void check_shop(int width, int height) {
  ImmTestHarness h;
  use_resolution(h, width, height);
  h.begin_frame();
  nested_shop_layout::build_shop(h.context(), h.root());
  h.layout_only(false, {width, height});

  const float sx = static_cast<float>(width) / 1280.f;
  const float sy = static_cast<float>(height) / 720.f;

  UIComponent *panel = h.find("shop_panel");
  UIComponent *title = h.find("shop_title");
  UIComponent *subtitle = h.find("shop_subtitle");
  UIComponent *coins = h.find("shop_coins");
  UIComponent *items = h.find("shop_items");
  UIComponent *footer = h.find("shop_footer");
  UIComponent *summary = h.find("shop_summary");
  UIComponent *checkout = h.find("shop_checkout");
  CHECK(panel && title && subtitle && coins && items && footer && summary &&
        checkout);
  if (!panel || !title || !subtitle || !coins || !items || !footer ||
      !summary || !checkout)
    return;

  // The panel: 64% x 82% of the root, put there by its absolute offset.
  const RectangleType p = panel->rect();
  CHECK_APPROX(p.x, 230.f * sx);
  CHECK_APPROX(p.y, 64.f * sy);
  CHECK_APPROX(p.width, 0.64f * static_cast<float>(width));
  CHECK_APPROX(p.height, 0.82f * static_cast<float>(height));

  const float pad_x = 24.f * sx;
  const float pad_y = 24.f * sy;
  const float content_x = p.x + pad_x;
  const float content_y = p.y + pad_y;
  const float content_w = p.width - 2.f * pad_x;
  const float content_h = p.height - 2.f * pad_y;
  const float gap = 12.f * sy;

  // percent() reads the content area. A title measured against the whole
  // panel would be 48*sx wider and run under the coin badge.
  CHECK_APPROX(title->rect().x, content_x);
  CHECK_APPROX(title->rect().y, content_y);
  CHECK_APPROX(title->rect().width, 0.70f * content_w);
  CHECK_APPROX(title->rect().height, 42.f * sy);
  CHECK_APPROX(subtitle->rect().width, content_w);
  CHECK_APPROX(subtitle->rect().y, content_y + 42.f * sy + gap);

  // The badge anchors to the trailing edge of the same content box, so its
  // right edge lines up with the column below it rather than with the
  // panel's border.
  CHECK_APPROX(coins->rect().x + coins->rect().width, content_x + content_w);
  CHECK_APPROX(coins->rect().y, content_y);
  CHECK(inside(coins->rect(), p));

  // expand() gets exactly what title, subtitle, footer and three gaps leave.
  const float footer_h = 50.f * sy;
  const RectangleType box = items->rect();
  CHECK_APPROX(box.x, content_x);
  CHECK_APPROX(box.width, content_w);
  CHECK_APPROX(box.y, content_y + 42.f * sy + gap + 24.f * sy + gap);
  CHECK_APPROX(box.height,
               content_h - 42.f * sy - 24.f * sy - footer_h - 3.f * gap);

  // The buttons themselves, which is the whole point of the exercise: inside
  // the column, inside the panel, stacked in order with the column's gap
  // between them, and as wide as the column's content area.
  const float item_pad_x = 16.f * sx;
  const float item_pad_y = 14.f * sy;
  RectangleType previous{};
  for (int i = 0; i < 5; ++i) {
    UIComponent *item = h.find("shop_item_" + std::to_string(i));
    CHECK(item != nullptr);
    if (!item)
      continue;
    const RectangleType r = item->rect();
    CHECK(r.width > 0.f && r.height > 0.f);
    CHECK_APPROX(r.x, box.x + item_pad_x);
    CHECK_APPROX(r.width, box.width - 2.f * item_pad_x);
    CHECK_APPROX(r.height, 62.f * sy);
    CHECK_APPROX(r.y, box.y + item_pad_y +
                          static_cast<float>(i) * (62.f + 10.f) * sy);
    CHECK(inside(r, box));
    CHECK(inside(r, p));
    if (i > 0)
      CHECK_APPROX(r.y - (previous.y + previous.height), 10.f * sy);
    previous = r;
  }

  // children() height takes the tallest flow child, and the expand() inside
  // the row absorbs the width the checkout button and the gap don't use.
  CHECK_APPROX(footer->rect().height, footer_h);
  CHECK_APPROX(footer->rect().y, box.y + box.height + gap);
  CHECK_APPROX(footer->rect().y + footer->rect().height,
               content_y + content_h);
  CHECK_APPROX(summary->rect().width, content_w - 170.f * sx - 16.f * sx);
  CHECK_APPROX(checkout->rect().x + checkout->rect().width,
               content_x + content_w);
  CHECK(inside(footer->rect(), p));

  // Nothing in the tree resolved to a negative or empty box.
  for (UIComponent *cmp :
       {panel, title, subtitle, coins, items, footer, summary, checkout})
    CHECK(cmp->rect().width > 0.f && cmp->rect().height > 0.f);
}

} // namespace

TEST(shop_nests_inside_its_absolute_panel_at_720p) { check_shop(1280, 720); }

TEST(shop_keeps_its_proportions_on_a_small_window) { check_shop(800, 500); }

// with_absolute_position stores the offset as layout position and clears the
// modifier translate, so the renderer can't apply it a second time on top of
// a subtree that already followed it.
TEST(absolute_offset_is_not_also_a_render_translate) {
  ImmTestHarness h;
  use_resolution(h, 1280, 720);
  h.begin_frame();
  nested_shop_layout::build_shop(h.context(), h.root());
  h.layout_only(false, {1280, 720});
  UIComponent *panel = h.find("shop_panel");
  CHECK(panel != nullptr);
  if (!panel)
    return;
  Entity &ent = UICollectionHolder::getEntityForID(panel->id).asE();
  CHECK(ent.has<HasUIModifiers>());
  if (ent.has<HasUIModifiers>()) {
    CHECK_APPROX(ent.get<HasUIModifiers>().translate_x, 0.f);
    CHECK_APPROX(ent.get<HasUIModifiers>().translate_y, 0.f);
  }
  CHECK(panel->absolute);
}

TEST(render_the_shop_when_a_screenshot_is_requested) {
  if (!shot_path)
    return;
  ImmTestHarness h;
  use_resolution(h, shot_width, shot_height);
  h.begin_frame();
  nested_shop_layout::build_shop(h.context(), h.root());
  h.layout_only(false, {shot_width, shot_height});

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());

  graphics::begin_frame();
  graphics::clear_background(h.context().theme.background);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();

  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories(
      std::filesystem::path(shot_path).parent_path());
  std::ofstream file(shot_path, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(shot_path) > 1000);
}

int main() {
  shot_path = std::getenv("AH_SHOT_PATH");
  if (const char *w = std::getenv("AH_SHOT_WIDTH"))
    shot_width = std::atoi(w);
  if (const char *ht = std::getenv("AH_SHOT_HEIGHT"))
    shot_height = std::atoi(ht);

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = shot_width;
  config.height = shot_height;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("nested shop layout");
  graphics::shutdown();
  return result;
}
