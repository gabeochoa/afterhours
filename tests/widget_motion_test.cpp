// widget_motion_test.cpp
// Opt-in motion the imm widgets own themselves: dropdown tray presence and
// chevron, the tab indicator's single Rect track, the index-slide helper,
// and the checkbox, radio and toggle state changes.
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

TEST(an_unanimated_dropdown_keeps_its_triangle_and_its_even_split) {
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
  CHECK(ent(h, "dropdown_indicator") != nullptr);
  CHECK(ent(h, "dropdown_value")->get<HasLabel>().label == "First");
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

TEST(draw_partial_measures_along_the_path_not_per_segment) {
  const Vector2Type path[] = {{0.f, 0.f}, {10.f, 0.f}, {10.f, 30.f}};
  std::vector<std::pair<Vector2Type, Vector2Type>> lines;
  auto sink = [&](Vector2Type a, Vector2Type b, float, Color) {
    lines.push_back({a, b});
  };
  draw_partial(path, 0.5f, 2.f, Color{255, 255, 255, 255}, sink);
  CHECK(lines.size() == 2);
  if (lines.size() == 2) {
    CHECK(lines[0].second.x == 10.f);
    CHECK_APPROX(lines[1].second.y, 10.f); // half of 40, not half of each arm
  }
  lines.clear();
  draw_partial(path, 0.f, 2.f, Color{}, sink);
  CHECK(lines.empty());
  draw_partial(path, 2.f, 2.f, Color{}, sink);
  CHECK(lines.size() == 2 && lines[1].second.y == 30.f);
}

namespace {
Entity &checkbox_indicator(Entity &row) {
  return UICollectionHolder::getEntityForID(
             row.get<UIComponent>().children.back())
      .asE();
}
} // namespace

TEST(an_animated_checkbox_draws_its_mark_in_and_crossfades_the_box) {
  ImmTestHarness h;
  bool value = false;
  auto emit = [&] {
    return checkbox(h.context(), mk(h.root(), 0), value,
                    ComponentConfig{}
                        .with_size({pixels(48), pixels(48)})
                        .with_widget_motion());
  };
  h.begin_frame();
  auto row = emit();
  h.layout_only();
  Entity &box = checkbox_indicator(row.ent());
  CHECK(!box.has<HasCheckboxMark>());
  const Color off = box.get<HasColor>().color();
  CHECK(off.r == h.context().theme.surface.r);

  value = true;
  h.begin_frame();
  emit();
  h.layout_only();
  advance(h, 0.06f);
  h.begin_frame();
  emit();
  h.render();
  CHECK(box.has<HasCheckboxMark>());
  const float progress = box.get<HasCheckboxMark>().progress;
  CHECK(progress > 0.1f && progress < 0.95f);
  const Color mid = box.get<HasColor>().color();
  CHECK(mid.b > off.b && mid.b < h.context().theme.primary.b);
  // The renderer really drew a shorter mark than the finished one.
  float drawn_length = 0.f;
  for (const auto &line : h.drawn("line"))
    if (line.entity_id == box.id)
      drawn_length += std::hypot(line.rect.width, line.rect.height);
  CHECK(drawn_length > 1.f);

  advance(h, 0.2f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(box.get<HasCheckboxMark>().progress, 1.f);
  CHECK(box.get<HasColor>().color().b == h.context().theme.primary.b);

  value = false;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(box.has<HasCheckboxMark>()); // it draws back out, it does not blink
  advance(h, 0.2f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(!box.has<HasCheckboxMark>());
  CHECK(box.get<HasColor>().color().b == off.b);
}

TEST(custom_checkbox_glyphs_keep_their_text_and_still_get_the_fade) {
  ImmTestHarness h;
  bool value = false;
  auto emit = [&] {
    return checkbox(h.context(), mk(h.root(), 0), value,
                    ComponentConfig{}
                        .with_size({pixels(64), pixels(48)})
                        .with_checkbox_indicators("yes", "no")
                        .with_widget_motion());
  };
  h.begin_frame();
  auto row = emit();
  h.layout_only();
  value = true;
  h.begin_frame();
  emit();
  advance(h, 0.05f);
  h.begin_frame();
  emit();
  h.layout_only();
  Entity &box = checkbox_indicator(row.ent());
  CHECK(!box.has<HasCheckboxMark>());
  CHECK(box.get<HasLabel>().label == "yes");
  CHECK(box.get<HasColor>().color().b > h.context().theme.surface.b);
  CHECK(box.get<HasColor>().color().b < h.context().theme.primary.b);
}

TEST(reduced_motion_lands_the_mark_and_fades_the_box) {
  ImmTestHarness h;
  bool value = false;
  auto emit = [&] {
    return checkbox(h.context(), mk(h.root(), 0), value,
                    ComponentConfig{}
                        .with_size({pixels(48), pixels(48)})
                        .with_widget_motion());
  };
  h.begin_frame();
  auto row = emit();
  h.layout_only();
  motion::set_reduced(true);
  value = true;
  h.begin_frame();
  emit();
  h.layout_only();
  Entity &box = checkbox_indicator(row.ent());
  CHECK(box.has<HasCheckboxMark>() &&
        box.get<HasCheckboxMark>().progress == 1.f);
  CHECK(box.get<HasColor>().color().b == h.context().theme.surface.b);
  advance(h, 0.2f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(box.get<HasColor>().color().b == h.context().theme.primary.b);
  motion::set_reduced(false);
}

TEST(a_radio_dot_pops_in_while_its_dash_gives_way) {
  ImmTestHarness h;
  size_t selected = 0;
  auto emit = [&] {
    return radio_group(h.context(), mk(h.root(), 0),
                       std::array<std::string_view, 3>{"Day", "Week", "Month"},
                       selected,
                       ComponentConfig{}
                           .with_size({pixels(240), pixels(44)})
                           .with_widget_motion());
  };
  h.begin_frame();
  emit();
  h.layout_only();
  auto dot = h.painted_part("radio_dot_1");
  auto dash = h.painted_part("radio_dash_1");
  CHECK(dot && dash);
  if (!dot || !dash)
    return;
  CHECK(dot->style.opacity == 0.f && dash->style.opacity == 1.f);

  selected = 1;
  h.begin_frame();
  emit();
  advance(h, 0.06f);
  h.begin_frame();
  emit();
  h.layout_only();
  dot = h.painted_part("radio_dot_1");
  dash = h.painted_part("radio_dash_1");
  const float dot_scale = dot->rect.width / 14.f;
  CHECK(dot_scale > 0.1f && dot_scale < 1.1f);
  CHECK(dot->style.opacity > 0.1f && dot->style.opacity < 1.f);
  CHECK(dash->style.opacity > 0.f && dash->style.opacity < 0.9f);
  CHECK(dash->rect.width < 9.6f);

  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  dot = h.painted_part("radio_dot_1");
  dash = h.painted_part("radio_dash_1");
  CHECK_APPROX(dot->rect.width / 14.f, 1.f);
  CHECK(dot->style.opacity == 1.f && dash->style.opacity == 0.f);
  CHECK(h.painted_part("radio_dot_0")->style.opacity == 0.f);
}

TEST(holding_a_toggle_widens_the_knob_towards_the_middle) {
  for (const bool on : {false, true}) {
    ImmTestHarness h;
    bool value = on;
    auto emit = [&] {
      return toggle_switch(h.context(), mk(h.root(), 0), value,
                           ComponentConfig{}
                               .with_size({pixels(260), pixels(44)})
                               .with_label("Wi-Fi")
                               .with_widget_motion());
    };
    // The knob travel is the older dt exponential; let it settle first.
    for (int i = 0; i < 40; ++i) {
      h.begin_frame();
      emit();
      h.layout_only();
    }
    UIComponent *track = h.find("toggle_track");
    auto knob = h.painted_part("toggle_knob");
    CHECK(track && knob);
    if (!track || !knob)
      continue;
    CHECK_APPROX(h.painted_part("toggle_knob")->rect.width, 20.f);
    const Rectangle rest = knob->rect;

    h.context().prev_active_id = track->id;
    h.begin_frame();
    emit();
    advance(h, 0.05f);
    h.begin_frame();
    emit();
    h.layout_only();
    CHECK(h.painted_part("toggle_knob")->rect.width > 20.5f && h.painted_part("toggle_knob")->rect.width < 24.5f);
    advance(h, 1.f);
    h.begin_frame();
    emit();
    h.layout_only();
    CHECK_APPROX(h.painted_part("toggle_knob")->rect.width, 24.f);
    CHECK_APPROX(h.painted_part("toggle_knob")->rect.height, 20.f);
    // The outer edge never moved, whichever end the knob is at.
    if (on)
      CHECK_APPROX(h.painted_part("toggle_knob")->rect.x + h.painted_part("toggle_knob")->rect.width, rest.x + rest.width);
    else
      CHECK_APPROX(h.painted_part("toggle_knob")->rect.x, rest.x);

    h.context().prev_active_id = h.context().ROOT;
    h.begin_frame();
    emit();
    advance(h, 1.f);
    h.begin_frame();
    emit();
    h.layout_only();
    CHECK_APPROX(h.painted_part("toggle_knob")->rect.width, 20.f);
  }
}

TEST(a_toggle_row_target_is_tall_enough_and_the_whole_row_toggles) {
  ImmTestHarness h;
  bool value = false;
  auto emit = [&] {
    return toggle_switch(h.context(), mk(h.root(), 0), value,
                         ComponentConfig{}
                             .with_size({pixels(300), pixels(28)})
                             .with_label("Bluetooth")
                             .with_toggle_row_target()
                             .with_debug_name("row"));
  };
  h.begin_frame();
  auto row = emit();
  h.layout_only();
  CHECK(row.cmp().rect().height >= 44.f);
  UIComponent *track = h.find("row_track");
  CHECK(track != nullptr);
  if (!track)
    return;
  // h720 units against this harness's 600px screen, and still a pill.
  CHECK_APPROX(track->rect().width, 52.f * 600.f / 720.f);
  CHECK_APPROX(track->rect().height, 28.f * 600.f / 720.f);
  const Color rest = ent(h, "row_track")->get<HasColor>().color();

  h.context().prev_hot_id = row.ent().id;
  h.begin_frame();
  emit();
  h.layout_only();
  const Color hovered = ent(h, "row_track")->get<HasColor>().color();
  CHECK(hovered.r > rest.r && hovered.g > rest.g);
  h.context().prev_hot_id = h.context().ROOT;

  // A press on the label, nowhere near the track.
  const Rectangle r = row.cmp().rect();
  click_at(h, r.x + 30.f, r.y + r.height * 0.5f);
  h.begin_frame();
  auto result = emit();
  h.layout_only();
  CHECK(value);
  CHECK(static_cast<bool>(result));
}

TEST(an_ordinary_toggle_row_does_not_toggle_from_its_label) {
  ImmTestHarness h;
  bool value = false;
  auto emit = [&] {
    return toggle_switch(h.context(), mk(h.root(), 0), value,
                         ComponentConfig{}
                             .with_size({pixels(300), pixels(28)})
                             .with_label("Bluetooth"));
  };
  h.begin_frame();
  auto row = emit();
  h.layout_only();
  CHECK_APPROX(h.find("toggle_track")->rect().width, 52.f);
  const Rectangle r = row.cmp().rect();
  click_at(h, r.x + 30.f, r.y + r.height * 0.5f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(!value);
}

TEST(a_fixed_slider_thumb_keeps_its_size_on_any_track) {
  const float thumb = 20.f * 600.f / 720.f;
  for (const float width : {200.f, 500.f}) {
    ImmTestHarness h;
    float value = 0.5f;
    auto emit = [&] {
      return slider(h.context(), mk(h.root(), 0), value,
                    ComponentConfig{}
                        .with_size({pixels(width), pixels(24)})
                        .with_fixed_slider_thumb());
    };
    h.begin_frame();
    auto row = emit();
    h.layout_only();
    h.begin_frame();
    emit();
    h.layout_only();
    auto handle = h.painted_part("slider_handle");
    UIComponent *bg = h.find("slider_background");
    CHECK(handle && bg);
    if (!handle || !bg)
      continue;
    CHECK_APPROX(handle->rect.width, thumb);
    CHECK_APPROX(handle->rect.height, thumb); // round, not an ellipse
    CHECK(row.cmp().rect().height >= 44.f);
    CHECK_APPROX(handle->rect.x - bg->rect().x,
                 0.5f * (bg->rect().width - thumb));
  }
  // The default handle is still a quarter of its track, which is the
  // compression a defaults change would have to answer for.
  ImmTestHarness h;
  float value = 0.5f;
  slider(h.context(), mk(h.root(), 0), value,
         ComponentConfig{}.with_size({pixels(200), pixels(24)}));
  h.layout_only();
  CHECK_APPROX(h.painted_part("slider_handle")->rect.width, 50.f);
}

TEST(a_fixed_thumb_drag_maps_over_the_track_minus_the_thumb) {
  ImmTestHarness h;
  float value = 0.f;
  const float thumb = 20.f * 600.f / 720.f;
  auto emit = [&] {
    return slider(h.context(), mk(h.root(), 0), value,
                  ComponentConfig{}
                      .with_size({pixels(320), pixels(24)})
                      .with_fixed_slider_thumb()
                      .with_widget_motion());
  };
  h.begin_frame();
  emit();
  h.layout_only();
  h.begin_frame();
  emit();
  h.layout_only();
  Entity *bg = ent(h, "slider_background");
  const Rectangle r = bg->get<UIComponent>().rect();
  CHECK_APPROX(h.painted_part("slider_handle")->rect.x, r.x);
  // A track press centres the thumb, so this x means a quarter of the travel.
  h.context().mouse.pos = {r.x + thumb * 0.5f + 0.25f * (r.width - thumb),
                           r.y + r.height * 0.5f};
  h.context().mouse.just_pressed = true;
  bg->get<HasDragListener>().cb(*bg);
  CHECK(std::fabs(bg->get<HasSliderState>().value - 0.25f) < 0.01f);
  // Position is not animated: the next build already has the knob there.
  h.context().mouse.just_pressed = false;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(h.painted_part("slider_handle")->rect.x - r.x,
               0.25f * (r.width - thumb));

  value = 1.f;
  h.begin_frame();
  emit();
  h.layout_only();
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(h.painted_part("slider_handle")->rect.x +
                   h.painted_part("slider_handle")->rect.width,
               r.x + r.width);
}

TEST(grabbing_a_slider_moves_only_its_colour_through_a_track) {
  ImmTestHarness h;
  float value = 0.5f;
  auto emit = [&] {
    return slider(h.context(), mk(h.root(), 0), value,
                  ComponentConfig{}
                      .with_size({pixels(320), pixels(24)})
                      .with_fixed_slider_thumb()
                      .with_widget_motion());
  };
  h.begin_frame();
  emit();
  h.layout_only();
  const Color rest = h.painted_part("slider_handle")->style.color;
  h.context().prev_active_id = ent(h, "slider_background")->id;
  h.begin_frame();
  emit();
  advance(h, 0.05f);
  h.begin_frame();
  emit();
  h.layout_only();
  const Color mid = h.painted_part("slider_handle")->style.color;
  CHECK(mid.r != rest.r || mid.g != rest.g || mid.b != rest.b);
  advance(h, 0.2f);
  h.begin_frame();
  emit();
  h.layout_only();
  const Color grabbed = h.painted_part("slider_handle")->style.color;
  CHECK(grabbed.r >= mid.r && grabbed.g >= mid.g);
  CHECK(grabbed.r > rest.r);

  h.context().prev_active_id = h.context().ROOT;
  ent(h, "slider_background")->get<HasDragListener>().down = false;
  h.begin_frame();
  emit();
  advance(h, 0.2f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(h.painted_part("slider_handle")->style.color.r == rest.r);
  CHECK(h.painted_part("slider_handle")->style.color.b == rest.b);
}

TEST(a_fixed_thumb_wins_over_a_styles_handle_and_keeps_its_colours) {
  ImmTestHarness h;
  float value = 0.5f;
  slider(h.context(), mk(h.root(), 0), value,
         ComponentConfig{}
             .with_size({pixels(320), pixels(24)})
             .with_slider_style(SliderStyle{.track = Color{10, 20, 30, 255},
                                            .fill = Color{200, 30, 90, 255},
                                            .handle = Color{30, 200, 90, 255},
                                            .handle_size = pixels(40.f),
                                            .track_thickness = pixels(8.f)})
             .with_fixed_slider_thumb(pixels(18.f)));
  h.layout_only();
  CHECK_APPROX(h.painted_part("slider_handle")->rect.width, 18.f);
  CHECK(h.painted_part("slider_handle")->style.color.g == 200);
  CHECK_APPROX(h.painted_part("slider_track")->rect.height, 8.f);
}

namespace {
float slide_x_of(Entity &e) {
  return e.has<HasUIModifiers>() ? e.get<HasUIModifiers>().translate_x : 0.f;
}
} // namespace

TEST(stepper_labels_slide_the_way_the_selection_went) {
  ImmTestHarness h;
  std::vector<std::string> options{"Low", "Medium", "High", "Ultra"};
  size_t index = 0;
  auto emit = [&] {
    return stepper(h.context(), mk(h.root(), 0), options, index,
                   ComponentConfig{}
                       .with_size({pixels(300), pixels(48)})
                       .with_widget_motion(),
                   3);
  };
  h.begin_frame();
  emit();
  h.layout_only();
  Entity *labels = ent(h, "stepper_labels");
  CHECK(labels != nullptr);
  if (!labels)
    return;
  CHECK(slide_x_of(*labels) == 0.f && opacity_of(*labels) == 1.f);

  index = 1;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(slide_x_of(*labels) > 5.f); // the next value comes from the right
  CHECK(opacity_of(*labels) < 0.2f);
  advance(h, 0.07f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(slide_x_of(*labels) > 0.f && slide_x_of(*labels) < 24.f);
  CHECK(opacity_of(*labels) > 0.2f && opacity_of(*labels) < 1.f);
  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(slide_x_of(*labels), 0.f);
  CHECK(opacity_of(*labels) == 1.f);

  index = 0;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(slide_x_of(*labels) < -5.f);
  advance(h, 1.f);
  h.begin_frame();
  emit();
  // Stepping back past the first option is one step back, not three forward.
  index = 3;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(slide_x_of(*labels) < -5.f);
}

TEST(a_navigation_bar_label_slides_and_reduced_motion_only_fades_it) {
  ImmTestHarness h;
  std::vector<std::string> options{"One", "Two", "Three"};
  size_t index = 0;
  auto emit = [&] {
    return navigation_bar(h.context(), mk(h.root(), 0), options, index,
                          ComponentConfig{}
                              .with_size({pixels(320), pixels(48)})
                              .with_widget_motion());
  };
  h.begin_frame();
  emit();
  h.layout_only();
  Entity *label = ent(h, "center_label");
  CHECK(label != nullptr);
  if (!label)
    return;
  index = 1;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(slide_x_of(*label) > 5.f);
  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(slide_x_of(*label), 0.f);

  motion::set_reduced(true);
  index = 2;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(slide_x_of(*label) == 0.f);
  CHECK(opacity_of(*label) < 0.2f);
  advance(h, 0.2f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(opacity_of(*label) == 1.f);
  motion::set_reduced(false);
}

TEST(an_arrow_click_slides_the_stepper_exactly_once) {
  ImmTestHarness h;
  std::vector<std::string> options{"Low", "Medium", "High"};
  size_t index = 0;
  auto emit = [&] {
    return stepper(h.context(), mk(h.root(), 0), options, index,
                   ComponentConfig{}
                       .with_size({pixels(300), pixels(48)})
                       .with_widget_motion());
  };
  h.begin_frame();
  emit();
  h.layout_only();
  const Rectangle r = h.find("stepper_right")->rect();
  click_at(h, r.x + r.width * 0.5f, r.y + r.height * 0.5f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(index == 1);
  // A real frame runs HandleClicks again, which clears the press. Without
  // that the stale flag steps the stepper on every build.
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<HasClickListener>())
      e->get<HasClickListener>().down = false;
  Entity *labels = ent(h, "stepper_labels");
  // The right arrow sits after the labels, so the cue starts on the frame
  // the new label actually appears.
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(slide_x_of(*labels) > 5.f);
  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  // It has settled, and a second build of the same index does not start it
  // again.
  CHECK_APPROX(slide_x_of(*labels), 0.f);
  CHECK(opacity_of(*labels) == 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(opacity_of(*labels) == 1.f);
}

TEST(a_styled_animated_dropdown_has_one_chevron_that_turns) {
  ImmTestHarness h;
  std::vector<std::string> options{"Harbour", "Open sea"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    ComponentConfig{}
                        .with_size({pixels(280), pixels(54)})
                        .with_debug_name_prefix("view")
                        .with_widget_motion()
                        .with_dropdown_chevron(ChevronStyle{
                            .size = 18,
                            .thickness = 3,
                            .color = Color{216, 164, 65, 255},
                            .inset = 16}));
  };
  h.begin_frame();
  auto holder = emit();
  h.layout_only();
  int chevrons = 0;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "view/dropdown_chevron")
      chevrons++;
  CHECK(chevrons == 1);
  Entity *chevron = ent(h, "view/dropdown_chevron");
  CHECK(chevron && ent(h, "view/dropdown_value"));
  if (!chevron)
    return;
  CHECK_APPROX(chevron->get<UIComponent>().rect().width, 18.f);
  holder.ent().get<HasDropdownState>().on = true;
  h.begin_frame();
  emit();
  advance(h, 1.f);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK_APPROX(rotation_of(*chevron), 180.f);
}

TEST(animated_named_parts_keep_their_style) {
  ImmTestHarness h;
  bool value = false;
  auto emit_box = [&] {
    return checkbox(h.context(), mk(h.root(), 0), value,
                    ComponentConfig{}
                        .with_size({pixels(48), pixels(48)})
                        .with_widget_motion()
                        .with_checkbox_mark_style(CheckboxMarkStyle{
                            .size_fraction = 0.7f,
                            .thickness = 4.f,
                            .color = Color{9, 200, 90, 255}}));
  };
  h.begin_frame();
  auto row = emit_box();
  h.layout_only();
  value = true;
  h.begin_frame();
  emit_box();
  advance(h, 0.06f);
  h.begin_frame();
  emit_box();
  h.layout_only();
  Entity &box = checkbox_indicator(row.ent());
  CHECK(box.has<HasCheckboxMark>());
  if (box.has<HasCheckboxMark>()) {
    const auto &mark = box.get<HasCheckboxMark>();
    CHECK(mark.progress > 0.1f && mark.progress < 0.95f);
    CHECK_APPROX(mark.size_fraction, 0.7f);
    CHECK(mark.thickness && *mark.thickness == 4.f);
    CHECK(mark.color && mark.color->g == 200);
  }

  size_t selected = 0;
  radio_group(h.context(), mk(h.root(), 1),
              std::array<std::string_view, 2>{"Day", "Week"}, selected,
              ComponentConfig{}
                  .with_size({pixels(240), pixels(44)})
                  .with_debug_name_prefix("when")
                  .with_widget_motion()
                  .with_radio_style(RadioStyle{.show_dash = false,
                                               .dot = Color{9, 200, 90, 255}}));
  h.layout_only();
  CHECK(h.painted_part("when/radio_dot_1").has_value());
  CHECK(!h.painted_part("when/radio_dash_1"));
}

TEST(an_explicit_toggle_style_keeps_its_pixels_in_a_row_target) {
  ImmTestHarness h;
  bool value = false;
  toggle_switch(h.context(), mk(h.root(), 0), value,
                ComponentConfig{}
                    .with_size({pixels(300), pixels(28)})
                    .with_label("Bluetooth")
                    .with_toggle_row_target()
                    .with_toggle_style(ToggleStyle{.track_width = 76,
                                                   .track_height = 38,
                                                   .padding = 5}));
  h.layout_only();
  // The harness screen is 600px tall, so the default track would scale
  // down; a style the caller wrote in pixels doesn't.
  CHECK_APPROX(h.find("toggle_track")->rect().width, 76.f);
  CHECK_APPROX(h.find("toggle_track")->rect().height, 38.f);
}

int main() { return ui_test::run_registered_tests("widget motion tests"); }
