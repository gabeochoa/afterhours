#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
TEST(subtree_renders_to_texture_without_sibling_or_main_leak) {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.begin_frame();
  auto subtree = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(40), pixels(40)})
                         .with_absolute_position(100, 100)
                         .with_custom_background(Color{220, 0, 0, 255})
                         .with_skip_grid_snap(true));
  div(h.context(), mk(subtree.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(20), pixels(20)})
          .with_custom_background(Color{0, 200, 0, 255})
          .with_skip_grid_snap(true));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_size({pixels(40), pixels(40)})
          .with_absolute_position(300, 100)
          .with_custom_background(Color{0, 0, 220, 255})
          .with_skip_grid_snap(true));
  h.layout_only();
  auto rt = load_render_texture(40, 40);
  RenderImm<ui_test::TestInputAction> renderer;
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  auto img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    auto px = [&](int x, int y) {
      const auto i = static_cast<size_t>(y * img->width + x) * 4;
      return std::array<int, 3>{img->pixels[i], img->pixels[i + 1], img->pixels[i + 2]};
    };
    CHECK((px(10, 10) == std::array<int, 3>{0, 200, 0}));
    CHECK((px(30, 30) == std::array<int, 3>{220, 0, 0}));
    bool any_blue = false;
    for (size_t i = 0; i + 2 < img->pixels.size(); i += 4)
      any_blue |= img->pixels[i + 2] > 150 && img->pixels[i] < 80;
    CHECK(!any_blue);
  }
  unload_render_texture(rt);
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  graphics::end_frame();
  auto main_img = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(main_img.has_value());
  if (main_img) {
    const auto i = static_cast<size_t>(110 * main_img->width + 110) * 4;
    CHECK(main_img->pixels[i] == 0 && main_img->pixels[i + 1] == 0);
  }
}

static std::array<int, 4> px4(const RGBACapture &img, int x, int y) {
  const auto i = static_cast<size_t>(y * img.width + x) * 4;
  return {img.pixels[i], img.pixels[i + 1], img.pixels[i + 2],
          img.pixels[i + 3]};
}

static bool near4(std::array<int, 4> p, int r, int g, int b, int a,
                  int tol = 16) {
  auto d = [&](int v, int e) { return v > e + tol || v + tol < e; };
  return !d(p[0], r) && !d(p[1], g) && !d(p[2], b) && !d(p[3], a);
}

static FontManager make_fonts() {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  return fonts;
}

TEST(subtree_clears_stale_pixels_and_keeps_alpha) {
  ui_test::ImmTestHarness h;
  FontManager fonts = make_fonts();
  h.begin_frame();
  auto subtree = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(40), pixels(40)})
                         .with_absolute_position(100, 100)
                         .with_custom_background(Color{255, 255, 255, 128})
                         .with_skip_grid_snap(true));
  h.layout_only();
  auto rt = load_render_texture(64, 64);
  // Prefill the target: nothing of this may survive the subtree pass.
  begin_texture_mode(rt);
  graphics::clear_background(Color{255, 0, 255, 255});
  end_texture_mode();
  RenderImm<ui_test::TestInputAction> renderer;
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  auto img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    CHECK(near4(px4(*img, 30, 30), 128, 128, 128, 128));
    CHECK((px4(*img, 50, 50) == std::array<int, 4>{0, 0, 0, 0}));
  }
  unload_render_texture(rt);
}

TEST(hidden_subtree_still_renders) {
  ui_test::ImmTestHarness h;
  FontManager fonts = make_fonts();
  h.begin_frame();
  auto wrapper = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(200), pixels(200)})
                         .with_absolute_position(0, 0)
                         .with_skip_grid_snap(true));
  auto subtree = div(h.context(), mk(wrapper.ent(), 0),
                     ComponentConfig{}
                         .with_size({pixels(40), pixels(40)})
                         .with_absolute_position(100, 100)
                         .with_custom_background(Color{220, 0, 0, 255})
                         .with_skip_grid_snap(true));
  div(h.context(), mk(subtree.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(20), pixels(20)})
          .with_custom_background(Color{0, 200, 0, 255})
          .with_skip_grid_snap(true));
  h.layout_only();
  auto rt = load_render_texture(40, 40);
  RenderImm<ui_test::TestInputAction> renderer;

  // Hidden ancestor: the detached subtree renders anyway.
  wrapper.ent().get<UIComponent>().should_hide = true;
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  auto img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    CHECK(near4(px4(*img, 10, 10), 0, 200, 0, 255));
    CHECK(near4(px4(*img, 30, 30), 220, 0, 0, 255));
  }
  CHECK(wrapper.ent().get<UIComponent>().should_hide);
  CHECK(subtree.ent().get<UIComponent>().parent == wrapper.ent().id);

  // Hidden root itself (both spellings): still renders, state restored.
  subtree.ent().get<UIComponent>().should_hide = true;
  subtree.ent().addComponent<ShouldHide>();
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    CHECK(near4(px4(*img, 10, 10), 0, 200, 0, 255));
    CHECK(near4(px4(*img, 30, 30), 220, 0, 0, 255));
  }
  CHECK(subtree.ent().get<UIComponent>().should_hide);
  CHECK(subtree.ent().has<ShouldHide>());
  unload_render_texture(rt);
}

TEST(ancestor_clip_transform_do_not_leak_opacity_preserved) {
  ui_test::ImmTestHarness h;
  FontManager fonts = make_fonts();
  h.begin_frame();
  auto wrapper = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(10), pixels(10)})
                         .with_absolute_position(0, 0)
                         .with_overflow(Overflow::Hidden)
                         .with_opacity(0.5f)
                         .with_translate(50.f, 50.f)
                         .with_skip_grid_snap(true));
  auto subtree = div(h.context(), mk(wrapper.ent(), 0),
                     ComponentConfig{}
                         .with_size({pixels(40), pixels(40)})
                         .with_absolute_position(100, 100)
                         .with_custom_background(Color{220, 0, 0, 255})
                         .with_skip_grid_snap(true));
  div(h.context(), mk(subtree.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(20), pixels(20)})
          .with_custom_background(Color{0, 200, 0, 255})
          .with_skip_grid_snap(true));
  h.layout_only();
  auto rt = load_render_texture(40, 40);
  RenderImm<ui_test::TestInputAction> renderer;
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  auto img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    // At the texture origin (no +50 ancestor translate), unclipped by the
    // 10x10 ancestor, at the preserved 50% effective opacity. The child
    // blends over the equally translucent root: (55,100,0) at 75% alpha.
    CHECK(near4(px4(*img, 10, 10), 55, 100, 0, 192));
    CHECK(near4(px4(*img, 35, 35), 110, 0, 0, 128));
  }
  unload_render_texture(rt);
}

TEST(subtree_paints_in_layer_order_and_keeps_context_cmds) {
  ui_test::ImmTestHarness h;
  FontManager fonts = make_fonts();
  h.begin_frame();
  auto subtree = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(40), pixels(40)})
                         .with_absolute_position(100, 100)
                         .with_custom_background(Color{220, 0, 0, 255})
                         .with_skip_grid_snap(true));
  auto blue = div(h.context(), mk(subtree.ent(), 0),
                  ComponentConfig{}
                      .with_size({pixels(20), pixels(20)})
                      .with_render_layer(5)
                      .with_custom_background(Color{0, 0, 220, 255})
                      .with_skip_grid_snap(true));
  auto green = div(h.context(), mk(subtree.ent(), 1),
                   ComponentConfig{}
                       .with_size({pixels(20), pixels(20)})
                       .with_custom_background(Color{0, 200, 0, 255})
                       .with_skip_grid_snap(true));
  h.layout_only();
  // Overlap the two children exactly; document order is blue then green,
  // layer order is green (0) then blue (5), so blue must win the centre.
  green.ent().get<UIComponent>().computed_rel =
      blue.ent().get<UIComponent>().computed_rel;
  const size_t cmds_before = h.context().render_cmds.size();
  auto rt = load_render_texture(40, 40);
  RenderImm<ui_test::TestInputAction> renderer;
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  auto img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    CHECK(near4(px4(*img, 10, 10), 0, 0, 220, 255));
    CHECK(near4(px4(*img, 30, 30), 220, 0, 0, 255));
  }
  CHECK(h.context().render_cmds.size() == cmds_before);
  unload_render_texture(rt);
}

TEST(subtree_paints_focus_ring) {
  ui_test::ImmTestHarness h;
  FontManager fonts = make_fonts();
  h.begin_frame();
  auto subtree = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(40), pixels(40)})
                         .with_absolute_position(100, 100)
                         .with_custom_background(Color{220, 0, 0, 255})
                         .with_skip_grid_snap(true));
  auto child = div(h.context(), mk(subtree.ent(), 0),
                   ComponentConfig{}
                       .with_size({pixels(20), pixels(20)})
                       .with_custom_background(Color{0, 200, 0, 255})
                       .with_skip_grid_snap(true));
  h.layout_only();
  h.context().visual_focus_id = child.ent().id;
  auto rt = load_render_texture(40, 40);
  RenderImm<ui_test::TestInputAction> renderer;
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  auto img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    // The focus ring sits inside the child's top edge; its colour has a
    // strong blue channel neither the red root nor the green child has.
    bool ring = false;
    for (int y = 2; y < 8 && !ring; ++y)
      for (int x = 6; x < 14; ++x)
        ring |= px4(*img, x, y)[2] > 120;
    CHECK(ring);
  }
  unload_render_texture(rt);
}

TEST(subtree_paints_scrollbar) {
  ui_test::ImmTestHarness h;
  FontManager fonts = make_fonts();
  h.begin_frame();
  auto subtree = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(40), pixels(40)})
                         .with_absolute_position(100, 100)
                         .with_overflow(Overflow::Scroll, Axis::Y)
                         .with_custom_background(Color{220, 0, 0, 255})
                         .with_skip_grid_snap(true));
  div(h.context(), mk(subtree.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(40), pixels(200)})
          .with_custom_background(Color{0, 200, 0, 255})
          .with_skip_grid_snap(true));
  h.layout_only();
  auto &scroll = subtree.ent().get<HasScrollView>();
  scroll.viewport_size = {40, 40};
  scroll.content_size = {40, 200};
  scroll.scrollbar_thumb_color = Color{231, 17, 53, 255};
  // Never rendered to screen: the scrollbar must still paint.
  subtree.ent().get<UIComponent>().was_rendered_to_screen = false;
  auto rt = load_render_texture(40, 40);
  RenderImm<ui_test::TestInputAction> renderer;
  render_subtree_to_texture(renderer, h.context(), fonts, subtree.ent(), rt);
  auto img = capture_render_texture_rgba(rt);
  CHECK(img.has_value());
  if (img) {
    bool thumb = false;
    for (int y = 0; y < 12 && !thumb; ++y)
      for (int x = 30; x < 40; ++x) {
        const auto p = px4(*img, x, y);
        thumb |= p[0] > 180 && p[1] < 80 && p[2] > 30 && p[2] < 100;
      }
    CHECK(thumb);
  }
  CHECK(!subtree.ent().get<UIComponent>().was_rendered_to_screen);
  unload_render_texture(rt);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("subtree texture");
  graphics::shutdown();
  return result;
}
