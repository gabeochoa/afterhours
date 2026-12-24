// A 1px divider through the real layout and post-layout systems.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/systems.h>
#include <afterhours/src/plugins/ui/utilities.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

template <typename T> void ensure_singleton() {
  if (EntityHelper::get_singleton_cmp<T>())
    return;
  Entity &e = EntityHelper::createPermanentEntity();
  e.addComponent<T>();
  EntityHelper::registerSingleton<T>(e);
}

ComponentConfig box(float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_skip_grid_snap(true);
}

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
  int overlay_clicks = 0;
  Entity *bar = nullptr;
  bool draggable_sidebar = false;
  bool overlay = false;

  Fixture() {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    ensure_singleton<UIEntityMappingCache>();
    ensure_singleton<DragGroupState>();
  }
  ~Fixture() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<TestInputAction>>());
  }

  void build() {
    auto &ctx = h.context();
    auto menu = div(ctx, mk(h.root(), 1),
                    box(800, 32)
                        .with_absolute_position(0, 0)
                        .with_flex_direction(FlexDirection::Row)
                        .with_debug_name("menu"));
    for (int i = 0; i < 4; i++)
      if (button(ctx, mk(menu.ent(), i), box(90, 32)))
        menu_clicks++;
    auto sidebar = div(ctx, mk(h.root(), 2),
                       box(320, 568)
                           .with_absolute_position(0, 32)
                           .with_flex_direction(FlexDirection::Column)
                           .with_no_wrap()
                           .with_debug_name("sidebar"));
    if (draggable_sidebar)
      sidebar.ent().addComponentIfMissing<HasDragListener>([](Entity &) {});
    auto files = div(ctx, mk(sidebar.ent(), 0),
                     box(320, std::max(10.f, pos - 32.f))
                         .with_overflow(Overflow::Scroll, Axis::Y)
                         .with_flex_direction(FlexDirection::Column)
                         .with_debug_name("files"));
    for (int i = 0; i < 40; i++)
      button(ctx, mk(files.ent(), i), box(320, 28));
    auto d = divider(ctx, mk(sidebar.ent(), 1), Axis::Y,
                     box(320, 1).with_debug_name("splitter"));
    bar = &d.ent();
    if (d)
      pos = std::clamp(pos + d.as<float>(), 150.f, 500.f);
    // The header button sits where the divider's expanded grip overlaps.
    auto log = div(ctx, mk(sidebar.ent(), 2),
                   box(320, std::max(10.f, 600.f - pos - 1.f))
                       .with_flex_direction(FlexDirection::Column)
                       .with_overflow(Overflow::Hidden, Axis::Y)
                       .with_debug_name("log"));
    if (button(ctx, mk(log.ent(), 0), box(320, 32)))
      log_clicks++;
    if (overlay &&
        button(ctx, mk(h.root(), 9),
               box(320, 60)
                   .with_absolute_position(0, 320)
                   .with_render_layer(50)))
      overlay_clicks++;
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
  // A drag delta lands on the frame after the systems see the press.
  void move(float y) {
    frame(y, true);
    frame(mouse_y, down);
  }
};

} // namespace

TEST(one_pixel_divider_reverses_at_both_clamps) {
  Fixture f;
  f.frame(340, false);
  f.move(340.5f);
  f.move(380.5f);
  CHECK(f.pos == 380.f);
  f.move(350.5f);
  f.move(595);
  CHECK(f.pos == 500.f);
  f.move(575);
  CHECK(f.pos == 480.f);
  f.move(0);
  CHECK(f.pos == 150.f);
  CHECK(f.menu_clicks == 0 && f.log_clicks == 0);
  f.move(20);
  CHECK(f.pos == 170.f);
  CHECK(f.bar->get<UIComponent>().rect().y == 170.f);
  f.frame(20, false);
  CHECK(!f.bar->get<HasDragListener>().down);
  f.frame(100, false);
  CHECK(f.pos == 170.f);
}

TEST(expanded_band_wins_over_the_pane_below) {
  Fixture f;
  f.frame(344, false);
  f.move(344);
  CHECK(f.h.context().active_id == f.bar->id);
  f.move(384);
  CHECK(f.log_clicks == 0);
  CHECK(f.pos == 380.f);
}

TEST(draggable_ancestor_does_not_steal_a_divider) {
  Fixture f;
  f.draggable_sidebar = true;
  f.frame(340, false);
  f.move(340.5f);
  f.move(380.5f);
  f.move(400.5f);
  CHECK(f.h.context().active_id == f.bar->id);
  CHECK(f.pos == 400.f);
}

TEST(overlay_still_wins_band) {
  Fixture f;
  f.overlay = true;
  f.frame(344, false);
  f.move(344);
  CHECK(f.overlay_clicks == 1);
  CHECK(f.h.context().active_id != f.bar->id);
}

int main() { return ui_test::run_registered_tests("divider capture"); }
