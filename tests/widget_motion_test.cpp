// widget_motion_test.cpp
// Opt-in motion the imm widgets own themselves: dropdown tray presence and
// chevron, the tab indicator's single Rect track, and the index-slide helper.
//
// Every case builds the real widget for several frames and advances the
// entity tracks the way AdvanceTracks does, then reads the tree the renderer
// will draw. Nothing here re-implements a spring to check a spring.

#include "ui_test_harness.h"

#include <cmath>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

Entity *ent(ImmTestHarness &h, const std::string &name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}

// Mounted this frame, which find() alone cannot say: a widget nothing built
// lately keeps its entity, it just stops being anyone's child.
bool mounted(Entity &parent, const std::string &name) {
  for (EntityID id : parent.get<UIComponent>().children) {
    auto child = UICollectionHolder::getEntityForID(id);
    if (child.valid() && child.asE().has<UIComponentDebug>() &&
        child.asE().get<UIComponentDebug>().name() == name)
      return true;
  }
  return false;
}

void advance(ImmTestHarness &h, float dt) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<motion::HasTracks>())
      e->get<motion::HasTracks>().advance(dt);
}

// One real pointer frame: hit resolution picks the target, then clicks fire.
void click_at(ImmTestHarness &h, float x, float y) {
  auto &ctx = h.context();
  ctx.mouse.pos = input::MousePosition{x, y};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> sys;
  sys.context = &ctx;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      sys.for_each_with(*e, e->get<UIComponent>(), e->get<HasClickListener>(),
                        0.f);
  ctx.mouse.just_pressed = false;
  ctx.mouse.left_down = false;
}

float rotation_of(Entity &e) {
  return e.has<HasUIModifiers>() ? e.get<HasUIModifiers>().rotation : 0.f;
}
float opacity_of(Entity &e) {
  return e.has<HasOpacity>() ? e.get<HasOpacity>().value : 1.f;
}

} // namespace

TEST(index_delta_slide_picks_a_side_and_wraps_only_when_asked) {
  const auto forward = index_delta_slide(0, 2, 24.f);
  CHECK(forward.delta == 2 && forward.direction == 1);
  CHECK(forward.from_x == 24.f); // the next thing comes in from the right
  const auto back = index_delta_slide(2, 0, 24.f);
  CHECK(back.delta == -2 && back.direction == -1 && back.from_x == -24.f);
  CHECK(index_delta_slide(1, 1, 24.f).from_x == 0.f);
  // A stepper stepping past the end moved forward one, not back three.
  const auto wrapped = index_delta_slide(3, 0, 24.f, 4);
  CHECK(wrapped.delta == 1 && wrapped.from_x == 24.f);
  CHECK(index_delta_slide(0, 3, 24.f, 4).delta == -1);
  CHECK(index_delta_slide(0, 2, 24.f, 4).delta == 2); // tie stays forward
}

TEST(an_unanimated_dropdown_keeps_its_glyph_and_its_even_split) {
  ImmTestHarness h;
  std::vector<std::string> options{"First", "Second"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    ComponentConfig{}
                        .with_size({pixels(400), pixels(40)})
                        .with_label("Mode"));
  };
  h.begin_frame();
  auto holder = emit();
  h.layout_only();
  CHECK(ent(h, "dropdown_chevron") == nullptr);
  Entity *trigger = ent(h, "option 1");
  CHECK(trigger != nullptr);
  if (!trigger)
    return;
  CHECK(trigger->get<HasLabel>().label == "First v");
  CHECK_APPROX(h.find("dropdown_label")->rect().width, 200.f);
  CHECK_APPROX(trigger->get<UIComponent>().rect().width, 200.f);

  holder.ent().get<HasDropdownState>().on = true;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(mounted(holder.ent(), "dropdown_options_tray"));
  holder.ent().get<HasDropdownState>().on = false;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(!mounted(holder.ent(), "dropdown_options_tray")); // gone at once
}

TEST(a_dropdown_label_can_take_the_width_it_needs) {
  for (const auto &[width, label_w] :
       {std::pair{pixels(120.f), 120.f}, std::pair{percent(0.25f), 100.f}}) {
    ImmTestHarness h;
    std::vector<std::string> options{"First", "Second"};
    size_t selected = 0;
    dropdown(h.context(), mk(h.root(), 0), options, selected,
             ComponentConfig{}
                 .with_size({pixels(400), pixels(40)})
                 .with_label("Mode")
                 .with_dropdown_label_width(width));
    h.layout_only();
    UIComponent *label = h.find("dropdown_label");
    UIComponent *trigger = h.find("option 1");
    CHECK(label && trigger);
    if (!label || !trigger)
      continue;
    CHECK_APPROX(label->rect().width, label_w);
    CHECK_APPROX(trigger->rect().width, 400.f - label_w);
  }
}

TEST(an_animated_dropdown_fades_its_tray_and_turns_its_chevron) {
  ImmTestHarness h;
  std::vector<std::string> options{"First", "Second", "Third"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    ComponentConfig{}
                        .with_size({pixels(300), pixels(40)})
                        .with_widget_motion());
  };
  h.begin_frame();
  auto holder = emit();
  h.layout_only();
  Entity *chevron = ent(h, "dropdown_chevron");
  CHECK(chevron != nullptr);
  if (!chevron)
    return;
  CHECK(rotation_of(*chevron) == 0.f);
  CHECK(ent(h, "dropdown_value")->get<HasLabel>().label == "First");

  holder.ent().get<HasDropdownState>().on = true;
  h.begin_frame();
  emit();
  h.layout_only();
  Entity *tray = ent(h, "dropdown_options_tray");
  CHECK(tray != nullptr && mounted(holder.ent(), "dropdown_options_tray"));
  if (!tray)
    return;
  CHECK(opacity_of(*tray) < 0.05f); // it starts from nothing

  advance(h, 0.06f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(opacity_of(*tray) > 0.05f && opacity_of(*tray) < 0.95f);
  CHECK(rotation_of(*chevron) > 5.f && rotation_of(*chevron) < 175.f);
  CHECK(!tray->has<Inert>()); // an entering tray already takes clicks

  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(opacity_of(*tray), 1.f);
  CHECK_APPROX(rotation_of(*chevron), 180.f);

  holder.ent().get<HasDropdownState>().on = false;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(mounted(holder.ent(), "dropdown_options_tray")); // exit has a tray
  CHECK(tray->has<Inert>());                             // but not its clicks
  advance(h, 0.06f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(mounted(holder.ent(), "dropdown_options_tray"));
  CHECK(opacity_of(*tray) > 0.05f && opacity_of(*tray) < 0.95f);
  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(!mounted(holder.ent(), "dropdown_options_tray"));
  CHECK_APPROX(rotation_of(*chevron), 0.f);
}

TEST(reduced_motion_lands_the_chevron_and_keeps_the_fade) {
  ImmTestHarness h;
  std::vector<std::string> options{"First", "Second"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    ComponentConfig{}
                        .with_size({pixels(300), pixels(40)})
                        .with_widget_motion());
  };
  h.begin_frame();
  auto holder = emit();
  h.layout_only();
  motion::set_reduced(true);
  holder.ent().get<HasDropdownState>().on = true;
  h.begin_frame();
  emit();
  h.layout_only();
  Entity *chevron = ent(h, "dropdown_chevron");
  Entity *tray = ent(h, "dropdown_options_tray");
  CHECK(chevron && tray);
  if (chevron && tray) {
    CHECK_APPROX(rotation_of(*chevron), 180.f); // no turn to watch
    CHECK(opacity_of(*tray) < 0.05f);           // the fade still runs
    advance(h, 0.2f);
    h.begin_frame();
    emit();
    h.layout_only();
    CHECK_APPROX(opacity_of(*tray), 1.f);
  }
  motion::set_reduced(false);
}

TEST(the_tab_indicator_glides_and_stretches_as_one_rect) {
  ImmTestHarness h;
  std::vector<std::string> tabs{"A", "Reports", "LongCategoryNameHere", "D"};
  size_t active = 0;
  float bar_w = 600.f;
  auto emit = [&] {
    return tab_container(h.context(), mk(h.root(), 0), tabs, active,
                         ComponentConfig{}
                             .with_size({pixels(bar_w), pixels(44)})
                             .with_debug_name("tabs")
                             .with_widget_motion());
  };
  h.begin_frame();
  auto holder = emit();
  h.layout_only();
  CHECK(!tab_previous_index(holder.ent()).has_value());
  h.begin_frame();
  emit();
  h.layout_only();
  UIComponent *indicator = h.find("tab_indicator");
  UIComponent *t0 = h.find("tab_0");
  UIComponent *t2 = h.find("tab_2");
  CHECK(indicator && t0 && t2);
  if (!indicator || !t0 || !t2)
    return;
  CHECK(t2->rect().width > t0->rect().width + 10.f); // uneven on purpose
  CHECK_APPROX(indicator->rect().x, t0->rect().x);
  CHECK_APPROX(indicator->rect().width, t0->rect().width);
  CHECK_APPROX(indicator->rect().height, 4.f);

  active = 2;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(tab_previous_index(holder.ent()) == std::optional<size_t>{0});
  CHECK_APPROX(indicator->rect().x, t0->rect().x); // still where it was
  // The active tab no longer draws a second underline of its own.
  CHECK(ent(h, "tab_2")->get<HasBorder>().border.bottom.thickness.value == 1.f);

  advance(h, 0.07f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(indicator->rect().x > t0->rect().x + 5.f);
  CHECK(indicator->rect().x < t2->rect().x - 5.f);
  CHECK(indicator->rect().width > t0->rect().width + 2.f);
  CHECK(indicator->rect().width < t2->rect().width - 2.f);

  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(indicator->rect().x, t2->rect().x);
  CHECK_APPROX(indicator->rect().width, t2->rect().width);

  // A resize is not a selection change: the idle indicator snaps to its tab
  // on the first build that can see the new rects.
  bar_w = 400.f;
  h.begin_frame();
  emit();
  h.layout_only();
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(indicator->rect().x, h.find("tab_2")->rect().x);
  CHECK_APPROX(indicator->rect().width, h.find("tab_2")->rect().width);
}

TEST(a_clicked_tab_remembers_where_the_selection_came_from) {
  ImmTestHarness h;
  std::vector<std::string> tabs{"One", "Two", "Three"};
  size_t active = 0;
  auto emit = [&] {
    return tab_container(h.context(), mk(h.root(), 0), tabs, active,
                         ComponentConfig{}
                             .with_size({pixels(600), pixels(44)})
                             .with_debug_name("tabs")
                             .with_widget_motion());
  };
  h.begin_frame();
  auto holder = emit();
  h.layout_only();
  h.begin_frame();
  emit();
  h.layout_only();
  const Rectangle r = h.find("tab_1")->rect();
  click_at(h, r.x + r.width * 0.5f, r.y + r.height * 0.5f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(active == 1);
  CHECK(tab_previous_index(holder.ent()) == std::optional<size_t>{0});
  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(h.find("tab_indicator")->rect().x, h.find("tab_1")->rect().x);
}

TEST(unanimated_tabs_keep_their_border_and_still_report_the_previous_tab) {
  ImmTestHarness h;
  std::vector<std::string> tabs{"One", "Two", "Three"};
  size_t active = 2;
  auto emit = [&] {
    return tab_container(h.context(), mk(h.root(), 0), tabs, active,
                         ComponentConfig{}
                             .with_size({pixels(600), pixels(44)})
                             .with_debug_name("tabs"));
  };
  h.begin_frame();
  auto holder = emit();
  h.layout_only();
  CHECK(ent(h, "tab_indicator") == nullptr);
  CHECK(ent(h, "tab_2")->get<HasBorder>().border.bottom.thickness.value == 4.f);
  tabs = {"Only"};
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(active == 0);
  CHECK(!tab_previous_index(holder.ent()).has_value()); // tab 2 is gone
}

TEST(reduced_motion_puts_the_indicator_straight_on_the_new_tab) {
  ImmTestHarness h;
  std::vector<std::string> tabs{"One", "Two", "Three"};
  size_t active = 0;
  auto emit = [&] {
    return tab_container(h.context(), mk(h.root(), 0), tabs, active,
                         ComponentConfig{}
                             .with_size({pixels(600), pixels(44)})
                             .with_widget_motion());
  };
  h.begin_frame();
  emit();
  h.layout_only();
  h.begin_frame();
  emit();
  h.layout_only();
  motion::set_reduced(true);
  active = 2;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(h.find("tab_indicator")->rect().x, h.find("tab_2")->rect().x);
  motion::set_reduced(false);
}

int main() { return ui_test::run_registered_tests("widget motion tests"); }
