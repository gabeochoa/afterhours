
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/imm_layout.h>
#include <afterhours/src/plugins/ui/systems.h>
#include <afterhours/src/plugins/ui/utilities.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

struct ContextSingleton {
  explicit ContextSingleton(ImmTestHarness &h) {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    if (!EntityHelper::has_singleton<UIEntityMappingCache>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      e.addComponent<UIEntityMappingCache>();
      EntityHelper::registerSingleton<UIEntityMappingCache>(e);
    }
    if (!EntityHelper::has_singleton<input::InputCollector>()) {
      input::add_singleton_components(EntityHelper::createPermanentEntity(),
                                      default_keymap<TestInputAction>());
    }
    if (!EntityHelper::has_singleton<DragGroupState>()) {
      Entity &e = EntityHelper::createPermanentEntity();
      e.addComponent<DragGroupState>();
      EntityHelper::registerSingleton<DragGroupState>(e);
    }
  }
  ~ContextSingleton() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<TestInputAction>>());
  }
};

static void run_layout_phase() {
  auto systems = make_layout_systems<TestInputAction>();
  run_systems_on_ui_entities(systems, 0.f);
}

static bool rect_eq(RectangleType a, RectangleType b) {
  return std::fabs(a.x - b.x) < 1.5f && std::fabs(a.y - b.y) < 1.5f &&
         std::fabs(a.width - b.width) < 1.5f &&
         std::fabs(a.height - b.height) < 1.5f;
}

TEST(first_frame_absolute_rail) {
  ImmTestHarness h;
  auto pane = div(h.context(), mk(h.root(), 100),
                  ComponentConfig{}
                      .with_size({pixels(400), pixels(583)})
                      .with_absolute_position(280.f, 67.f));
  auto rail = div(h.context(), mk(pane.ent(), 7400),
                  ComponentConfig{}
                      .with_size({pixels(10), pixels(577)})
                      .with_absolute_position(384.f, 6.f));

  auto stale = rail.cmp().rect();
  CHECK_APPROX(stale.width, 0.f);

  auto now = rail.rect_now();
  CHECK_APPROX(now.x, 664.f);
  CHECK_APPROX(now.y, 73.f);
  CHECK_APPROX(now.width, 10.f);
  CHECK_APPROX(now.height, 577.f);
  CHECK(h.context().point_in(rail.id(), {669.f, 100.f}));
  CHECK(!h.context().point_in(rail.id(), {100.f, 100.f}));
  CHECK(rail.point_in({669.f, 100.f}));

  h.layout_only();
  CHECK(rect_eq(now, rail.cmp().rect()));
}

TEST(flow_widget_same_frame) {
  ImmTestHarness h;
  auto pane = div(h.context(), mk(h.root(), 100),
                  ComponentConfig{}
                      .with_size({pixels(300), pixels(200)})
                      .with_flex_direction(FlexDirection::Column));
  div(h.context(), mk(pane.ent(), 0),
      ComponentConfig{}.with_size({pixels(300), pixels(50)}));
  auto body = div(h.context(), mk(pane.ent(), 1),
                  ComponentConfig{}.with_size({pixels(300), pixels(80)}));

  auto now = body.rect_now();
  CHECK_APPROX(now.y, 50.f);
  CHECK_APPROX(now.height, 80.f);

  h.layout_only();
  CHECK(rect_eq(now, body.cmp().rect()));
}

TEST(resized_widget_same_frame) {
  ImmTestHarness h;
  auto build = [&](float pane_w, float rail_x) {
    h.begin_frame();
    auto pane = div(h.context(), mk(h.root(), 100),
                    ComponentConfig{}
                        .with_size({pixels(pane_w), pixels(583)})
                        .with_absolute_position(280.f, 67.f));
    return div(h.context(), mk(pane.ent(), 7400),
               ComponentConfig{}
                   .with_size({pixels(10), pixels(577)})
                   .with_absolute_position(rail_x, 6.f));
  };

  auto rail1 = build(400.f, 384.f);
  auto f1 = rail1.rect_now();
  h.layout_only();
  CHECK(rect_eq(f1, rail1.cmp().rect()));

  auto rail2 = build(500.f, 484.f);
  auto f2 = rail2.rect_now();
  CHECK_APPROX(f2.x, 764.f);
  h.layout_only();
  CHECK(rect_eq(f2, rail2.cmp().rect()));
}

TEST(moved_ancestor_same_frame) {
  ImmTestHarness h;
  auto build = [&](float pane_x) {
    h.begin_frame();
    auto pane = div(h.context(), mk(h.root(), 100),
                    ComponentConfig{}
                        .with_size({pixels(400), pixels(583)})
                        .with_absolute_position(pane_x, 67.f));
    return div(h.context(), mk(pane.ent(), 7400),
               ComponentConfig{}
                   .with_size({pixels(10), pixels(577)})
                   .with_absolute_position(384.f, 6.f));
  };

  auto rail1 = build(280.f);
  auto f1 = rail1.rect_now();
  CHECK_APPROX(f1.x, 664.f);
  h.layout_only();
  CHECK(rect_eq(f1, rail1.cmp().rect()));

  // Pure move: same sizes, pane 100px right. The pane still carries its
  // old computed values, so a sentinel-only ancestor check takes the
  // subtree path and answers 664; the move must be seen as dirty and
  // fall back to a root layout.
  auto rail2 = build(380.f);
  auto f2 = rail2.rect_now();
  CHECK_APPROX(f2.x, 764.f);
  h.layout_only();
  CHECK(rect_eq(f2, rail2.cmp().rect()));
}

TEST(flow_sibling_growth_moves_absolute_child) {
  ImmTestHarness h;
  auto build = [&](float spacer_h) {
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}.with_size({pixels(400), pixels(spacer_h)}));
    auto pane = div(h.context(), mk(h.root(), 1),
                    ComponentConfig{}.with_size({pixels(400), pixels(200)}));
    return div(h.context(), mk(pane.ent(), 0),
               ComponentConfig{}
                   .with_size({pixels(10), pixels(50)})
                   .with_absolute_position(10.f, 10.f));
  };

  auto rail1 = build(50.f);
  auto f1 = rail1.rect_now();
  CHECK_APPROX(f1.y, 60.f);
  h.layout_only();
  CHECK(rect_eq(f1, rail1.cmp().rect()));

  // The pane itself is unchanged and clean; a dirty flow sibling above
  // it shifts it, so the subtree shortcut must not run.
  auto rail2 = build(150.f);
  auto f2 = rail2.rect_now();
  CHECK_APPROX(f2.y, 160.f);
  h.layout_only();
  CHECK(rect_eq(f2, rail2.cmp().rect()));
}

TEST(rect_now_uses_theme_text_scale) {
  auto build_label = [](ImmTestHarness &h) {
    return div(h.context(), mk(h.root(), 0),
               ComponentConfig{}
                   .with_label("Hello world")
                   .with_size({Size{.dim = Dim::Text},
                               Size{.dim = Dim::Text}})
                   .with_font_size(FontSize::Medium)
                   .with_text_inset(0));
  };
  float w1 = 0.f;
  {
    ImmTestHarness h;
    auto label = build_label(h);
    w1 = label.rect_now().width;
    CHECK(w1 > 0.f);
  }
  {
    ImmTestHarness h;
    ContextSingleton singletons(h);
    h.context().theme.text_scale = 2.f;
    imm::ThemeDefaults::get().theme.text_scale = 2.f;
    auto label = build_label(h);
    auto now = label.rect_now();
    CHECK(now.width > w1 + 10.f);
    run_layout_phase();
    CHECK(rect_eq(now, label.cmp().rect()));
    imm::ThemeDefaults::get().theme.text_scale = 1.f;
  }
}

TEST(rect_now_reuses_mapping_cache_and_clears_dirty) {
  ImmTestHarness h;
  ContextSingleton singletons(h);
  auto *cache = EntityHelper::get_singleton_cmp<UIEntityMappingCache>();
  CHECK(cache != nullptr);
  cache->components.clear();

  auto pane = div(h.context(), mk(h.root(), 100),
                  ComponentConfig{}
                      .with_size({pixels(400), pixels(583)})
                      .with_absolute_position(280.f, 67.f));
  auto rail = div(h.context(), mk(pane.ent(), 7400),
                  ComponentConfig{}
                      .with_size({pixels(10), pixels(577)})
                      .with_absolute_position(384.f, 6.f));
  CHECK(pane.cmp().size_dirty);

  auto now = rail.rect_now();
  CHECK_APPROX(now.x, 664.f);
  // The shared cache was refreshed in place, not bypassed by a private
  // mapping, and the widgets rect_now laid out no longer read dirty.
  CHECK(cache->components.size() > static_cast<size_t>(rail.id()));
  CHECK(cache->components[static_cast<size_t>(rail.id())] == &rail.ent());
  CHECK(!pane.cmp().size_dirty);
  CHECK(!rail.cmp().size_dirty);
}

int main() { return ui_test::run_registered_tests("build_geometry"); }
