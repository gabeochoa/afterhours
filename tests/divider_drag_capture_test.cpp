// A 1px divider through the real layout and post-layout systems: menu
// buttons above it, a scrolling pane, and a log header button directly
// below the line, which is where its expanded grip overlaps.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/systems.h>
#include <afterhours/src/plugins/ui/utilities.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

struct Fixture {
  ImmTestHarness h;
  std::vector<std::unique_ptr<SystemBase>> layout =
      make_layout_systems<TestInputAction>();
  std::vector<std::unique_ptr<SystemBase>> post =
      make_post_layout_systems<TestInputAction>();
  float pos = 340.f;
  float mouse_y = 340.f;
  bool down = false;
  int menu_clicks = 0;
  int log_clicks = 0;
  Entity *bar = nullptr;
  bool draggable_sidebar = false;
  bool overlay = false;
  int overlay_clicks = 0;
  std::string stage;

  Fixture() {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    if (!EntityHelper::get_singleton_cmp<UIEntityMappingCache>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      e.addComponent<UIEntityMappingCache>();
      EntityHelper::registerSingleton<UIEntityMappingCache>(e);
    }
    if (!EntityHelper::get_singleton_cmp<DragGroupState>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      e.addComponent<DragGroupState>();
      EntityHelper::registerSingleton<DragGroupState>(e);
    }
  }
  ~Fixture() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<TestInputAction>>());
  }

  void build() {
    auto &ctx = h.context();
    // Menu bar with real buttons across the top.
    auto menu = div(ctx, mk(h.root(), 1),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(800), pixels(32)})
                        .with_absolute_position(0, 0)
                        .with_skip_grid_snap(true)
                        .with_flex_direction(FlexDirection::Row)
                        .with_custom_background(Color{35, 38, 48, 255})
                        .with_debug_name("menu"));
    for (int i = 0; i < 4; i++) {
      auto b = button(ctx, mk(menu.ent(), i),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(90), pixels(32)})
                          .with_label(fmt::format("Menu {}", i))
                          .with_font_size(15.f)
                          .with_custom_background(Color{35, 38, 48, 255})
                          .with_custom_text_color(Color{210, 215, 228, 255})
                          .with_corner_radius(0.f)
                          .with_debug_name(fmt::format("menu_{}", i)));
      if (b)
        menu_clicks++;
    }
    auto sidebar = div(ctx, mk(h.root(), 2),
                       ComponentConfig{}
                           .with_size(ComponentSize{pixels(320), pixels(568)})
                           .with_absolute_position(0, 32)
                           .with_skip_grid_snap(true)
                           .with_flex_direction(FlexDirection::Column)
                           .with_no_wrap()
                           .with_debug_name("sidebar"));
    if (draggable_sidebar)
      sidebar.ent().addComponentIfMissing<HasDragListener>([](Entity &) {});
    auto files = div(ctx, mk(sidebar.ent(), 0),
                     ComponentConfig{}
                         .with_size(ComponentSize{
                             pixels(320), pixels(std::max(10.f, pos - 32.f))})
                         .with_skip_grid_snap(true)
                         .with_overflow(Overflow::Scroll, Axis::Y)
                         .with_flex_direction(FlexDirection::Column)
                         .with_custom_background(Color{24, 27, 34, 255})
                         .with_debug_name("files"));
    for (int i = 0; i < 40; i++)
      button(ctx, mk(files.ent(), i),
             ComponentConfig{}
                 .with_size(ComponentSize{pixels(320), pixels(28)})
                 .with_label(fmt::format("file-{:02}.cpp", i))
                 .with_font_size(16.f)
                 .with_custom_background(Color{24, 27, 34, 255})
                 .with_custom_text_color(Color{185, 192, 208, 255})
                 .with_alignment(TextAlignment::Left)
                 .with_text_inset(16.f, 0.f)
                 .with_corner_radius(0.f)
                 .with_debug_name(fmt::format("file_{}", i)));
    auto d = divider(ctx, mk(sidebar.ent(), 1), Axis::Y,
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(320), pixels(1)})
                         .with_skip_grid_snap(true)
                         .with_custom_background(Color{90, 160, 255, 255})
                         .with_debug_name("splitter"));
    bar = &d.ent();
    if (d)
      pos = std::clamp(pos + d.as<float>(), 150.f, 500.f);
    // Log header button immediately below the line, then rows.
    auto log =
        div(ctx, mk(sidebar.ent(), 2),
            ComponentConfig{}
                .with_size(ComponentSize{
                    pixels(320), pixels(std::max(10.f, 600.f - pos - 1.f))})
                .with_skip_grid_snap(true)
                .with_flex_direction(FlexDirection::Column)
                .with_overflow(Overflow::Hidden, Axis::Y)
                .with_custom_background(Color{20, 22, 28, 255})
                .with_debug_name("log"));
    auto head = button(ctx, mk(log.ent(), 0),
                       ComponentConfig{}
                           .with_size(ComponentSize{pixels(320), pixels(32)})
                           .with_label("COMMIT HISTORY")
                           .with_font_size(14.f)
                           .with_custom_background(Color{20, 22, 28, 255})
                           .with_custom_text_color(Color{150, 158, 175, 255})
                           .with_alignment(TextAlignment::Left)
                           .with_text_inset(16.f, 0.f)
                           .with_corner_radius(0.f)
                           .with_debug_name("log_header"));
    if (head)
      log_clicks++;
    for (int i = 0; i < 10; i++)
      div(ctx, mk(log.ent(), i + 1),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(320), pixels(28)})
              .with_label(fmt::format("commit {}", i))
              .with_font_size(16.f)
              .with_custom_background(colors::transparent())
              .with_custom_text_color(Color{170, 178, 195, 255})
              .with_alignment(TextAlignment::Left)
              .with_text_inset(16.f, 0.f));
    if (!stage.empty()) {
      div(ctx, mk(h.root(), 7),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(300), pixels(30)})
              .with_absolute_position(10, 562)
              .with_skip_grid_snap(true)
              .with_label(stage)
              .with_font_size(17.f)
              .with_custom_text_color(Color{235, 238, 245, 255})
              .with_custom_background(Color{13, 15, 20, 255})
              .with_alignment(TextAlignment::Left)
              .with_text_inset(10.f, 0.f)
              .with_ignore_pointer_events(true));
      div(ctx, mk(h.root(), 8),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(14), pixels(14)})
              .with_absolute_position(153, mouse_y - 7)
              .with_skip_grid_snap(true)
              .with_custom_background(Color{255, 90, 70, 255})
              .with_corner_radius(7.f)
              .with_ignore_pointer_events(true)
              .with_debug_name("pointer"));
    }
    if (overlay) {
      auto b = button(ctx, mk(h.root(), 9),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(320), pixels(60)})
                          .with_absolute_position(0, 320)
                          .with_skip_grid_snap(true)
                          .with_render_layer(50)
                          .with_label("menu")
                          .with_debug_name("overlay"));
      if (b)
        overlay_clicks++;
    }
  }

  void frame(float y, bool left) {
    auto &m = h.context().mouse;
    m.delta = {0.f, y - mouse_y};
    mouse_y = y;
    m.pos = {160.f, y};
    m.just_pressed = left && !down;
    m.just_released = !left && down;
    down = left;
    m.left_down = left;
    if (m.just_pressed) {
      m.press_pos = m.pos;
      m.press_moved = false;
    }
    if (!left)
      m.press_moved = false;
    else if (std::abs(y - m.press_pos.y) > 6.f)
      m.press_moved = true;
    m.moved_this_frame = m.delta.y != 0.f;
    h.begin_frame();
    h.context().render_cmds.clear();
    build();
    run_systems_on_ui_entities(layout, 0.016f);
    run_systems_on_ui_entities(post, 0.016f);
  }
  void settle() { frame(mouse_y, down); }
};

} // namespace

TEST(one_pixel_divider_remembers_clamp_overshoot) {
  Fixture f;
  f.frame(340, false);
  f.frame(340.5f, true);
  f.settle();
  f.frame(380.5f, true);
  f.settle();
  CHECK(f.pos == 380.f);
  f.frame(350.5f, true);
  f.settle();
  f.frame(595, true);
  f.settle();
  CHECK(f.pos == 500.f);
  f.frame(575, true);
  f.settle();
  CHECK(f.pos == 500.f); // still past the clamp, so the bar stays
  f.frame(0, true);
  f.settle();
  CHECK(f.pos == 150.f);
  CHECK(f.menu_clicks == 0 && f.log_clicks == 0);
  f.frame(20, true);
  f.settle();
  CHECK(f.pos == 150.f);
  CHECK(f.bar->get<UIComponent>().rect().y == 150.f);
  f.frame(20, false);
  CHECK(!f.bar->get<HasDragListener>().down);
  f.frame(100, false);
  CHECK(f.pos == 150.f);
}

TEST(expanded_band_wins_over_the_pane_below) {
  Fixture f;
  f.frame(344, false);
  f.frame(344, true);
  f.settle();
  f.frame(384, true);
  f.settle();
  CHECK(f.log_clicks == 0);
  CHECK(f.pos == 380.f);
}

TEST(draggable_ancestor_does_not_steal_a_divider) {
  Fixture f;
  f.draggable_sidebar = true;
  f.frame(340, false);
  f.frame(340.5f, true);
  f.settle();
  f.frame(380.5f, true);
  f.settle();
  f.frame(400.5f, true);
  f.settle();
  CHECK(f.h.context().active_id == f.bar->id);
  CHECK(f.pos == 400.f);
}
TEST(overlay_still_wins_band) {
  Fixture f;
  f.overlay = true;
  f.frame(344, false);
  f.frame(344, true);
  f.settle();
  CHECK(f.overlay_clicks == 1);
  CHECK(f.h.context().active_id != f.bar->id);
}

TEST(showcase_png) {
  Fixture f;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  std::vector<std::vector<uint8_t>> panels;
  const auto shoot = [&] {
    graphics::begin_frame();
    graphics::clear_background(Color{13, 15, 20, 255});
    RenderImm<TestInputAction>{}.for_each_with_derived(
        f.h.root(), f.h.context(), fonts, 0.f);
    graphics::end_frame();
    auto capture = capture_render_texture_rgba(graphics::get_render_texture());
    CHECK(capture.has_value());
    if (capture)
      panels.push_back(capture->pixels);
  };
  const auto labelled_settle = [&](std::string label) {
    f.stage = std::move(label);
    f.settle();
    shoot();
  };
  f.frame(344, false);
  f.frame(344, true);
  labelled_settle("1  pressed in the band");
  CHECK(f.h.context().active_id == f.bar->id);
  f.frame(0, true);
  labelled_settle("2  held at the top clamp");
  CHECK(f.pos == 150.f);
  f.frame(20, true);
  labelled_settle("3  back 20px, still clamped");
  CHECK(f.pos == 150.f);
  f.frame(20, false);
  f.frame(120, false);
  labelled_settle("4  released, pointer moved");
  CHECK(f.pos == 150.f);
  CHECK(panels.size() == 4);
  if (panels.size() != 4)
    return;
  constexpr int PANEL_W = 340, PANEL_H = 600, SRC_W = 800;
  std::vector<uint8_t> out(static_cast<size_t>(PANEL_W * 4) * PANEL_H * 4);
  for (int panel = 0; panel < 4; panel++)
    for (int y = 0; y < PANEL_H; y++)
      std::copy_n(panels[panel].begin() + static_cast<size_t>(y) * SRC_W * 4,
                  PANEL_W * 4,
                  out.begin() + (static_cast<size_t>(y) * PANEL_W * 4 +
                                 static_cast<size_t>(panel) * PANEL_W) *
                                    4);
  raylib::Image img{out.data(), PANEL_W * 4, PANEL_H, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-049.png"));
  img.data = nullptr;
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  int r = ui_test::run_registered_tests("divider capture");
  graphics::shutdown();
  return r;
}
