// Text meeting controls: one field in a focus group and a scroll view,
// text facts on a stored result, dotted rings beside a focus border.
#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/styled_text.h>
#include <afterhours/src/plugins/ui/text_input/text_input.h>

#include <array>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using Action = ui_test::TestInputAction;
namespace ti = afterhours::text_input;

namespace {
Entity *by_name(ImmTestHarness &h, const char *name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}
ComponentConfig box(float w = 220.f, float h = 44.f) {
  return ComponentConfig{}.with_size(ComponentSize{pixels(w), pixels(h)})
      .with_skip_grid_snap(true);
}
void key(ImmTestHarness &h, Action action) {
  h.context().last_action = action;
  h.context().process_tabbing(h.context().focus_id);
  h.context().last_action = Action::None;
}
} // namespace

TEST(a_growing_field_keeps_its_group_and_its_draft) {
  ImmTestHarness h;
  auto &ctx = h.context();
  std::string text = "north gate";
  EntityID first = -1, last = -1, after = -1;
  Entity *field = nullptr;
  const auto build = [&](bool grown, bool disabled = false) {
    h.begin_frame();
    auto group = div(ctx, mk(h.root(), 0),
                     box(320.f, 260.f)
                         .with_flex_direction(FlexDirection::Column)
                         .with_focus_group());
    first = button(ctx, mk(group.ent(), 0), box()).ent().id;
    auto result = text_field(
        ctx, mk(group.ent(), 1), text,
        box().with_multiline(grown).with_disabled(disabled)
            .with_debug_name("composer"));
    field = &result.ent();
    last = button(ctx, mk(group.ent(), 2), box()).ent().id;
    after = button(ctx, mk(h.root(), 1), box()).ent().id;
    h.layout_only();
  };
  build(false);
  build(false);
  ctx.prepare_focus_order();
  ctx.set_focus(first);
  key(h, Action::WidgetDown);
  Entity *inner = by_name(h, "text_input_field");
  CHECK(inner && ctx.has_focus(inner->id));
  if (!inner)
    return;
  auto &state = field->get<ti::HasTextInputState>();
  state.cursor_position = 5;
  // Growing doesn't change which stop the group remembers.
  build(true);
  build(true);
  CHECK(state.multiline && state.cursor_position == 5);
  CHECK(state.text() == "north gate");
  key(h, Action::WidgetDown);
  CHECK(ctx.has_focus(inner->id)); // caret arrows, not group arrows
  key(h, Action::WidgetNext);
  CHECK(ctx.has_focus(after));

  // Disabled while focused: eviction stays in the group.
  ctx.prepare_focus_order();
  ctx.set_focus(inner->id);
  ctx.focus_order.clear();
  build(true, true);
  ctx.prepare_focus_order();
  CHECK(ctx.has_focus(last));
}

TEST(text_facts_live_in_a_container_and_die_with_the_field) {
  ImmTestHarness h;
  std::string text = "draft";
  h.begin_frame();
  auto field = text_field(h.context(), mk(h.root(), 0), text,
                          box().with_multiline(true));
  h.layout_only();
  std::array<ElementResult, 2> stored;
  stored[0] = ElementResult::for_text_field(field.ent(), true, true);
  CHECK(!stored[1].changed() && !stored[1].submitted() && !stored[1].live());
  CHECK(stored[0].changed() && stored[0].submitted());
  field.ent().cleanup = true;
  CHECK(!stored[0].live());
  CHECK(!stored[0].changed() && !stored[0].submitted());
  CHECK(!stored[0].clicked() && !stored[0].dragging());
}

TEST(a_dotted_ring_and_a_focus_border_are_separate_answers) {
  ImmTestHarness h;
  auto &ctx = h.context();
  std::string text = "draft";
  Entity *field = nullptr;
  const auto build = [&](bool border) {
    h.begin_frame();
    ComponentConfig config = box().with_multiline(true)
                                 .with_focus_ring_dotted()
                                 .with_debug_name("field");
    if (border)
      config.with_text_focus_border(Color{10, 200, 90, 255}, 2.f,
                                    BorderStyle::Dotted);
    else
      config.without_text_focus_border();
    field = &text_field(ctx, mk(h.root(), 0), text, config).ent();
    h.layout_only();
  };
  build(true);
  Entity *inner = by_name(h, "text_area_field");
  CHECK(inner != nullptr);
  if (!inner)
    return;
  ctx.set_focus(inner->id);
  build(true);
  CHECK(field->get<UIComponent>().focus_ring_dotted == true);
  CHECK(inner->has<HasBorder>());
  if (inner->has<HasBorder>())
    CHECK(inner->get<HasBorder>().border.top.style == BorderStyle::Dotted);
  // No focus border leaves the resting edge, but the ring request stays.
  const auto resting = inner->get<HasBorder>().border.top.color;
  build(false);
  CHECK(field->get<UIComponent>().focus_ring_dotted == true);
  CHECK(inner->get<HasBorder>().border.top.color.g != resting.g ||
        inner->get<HasBorder>().border.top.style != BorderStyle::Dotted);
}

TEST(a_grown_field_claims_only_the_wheel_it_uses) {
  ImmTestHarness h;
  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();
  std::string text;
  for (int i = 0; i < 30; ++i)
    text += "a line of the draft\n";
  Entity *outer = nullptr;
  Entity *area = nullptr;
  const auto build = [&] {
    h.begin_frame();
    auto o = div(h.context(), mk(h.root(), 0),
                 box(300.f, 300.f).with_absolute_position(0, 0)
                     .with_overflow(Overflow::Scroll, Axis::Y));
    outer = &o.ent();
    area = &text_field(h.context(), mk(o.ent(), 0), text,
                       box(200.f, 80.f).with_multiline(true)
                           .with_line_height(pixels(20.f)))
                .ent();
    h.layout_only();
    outer->get<HasScrollView>().content_size = {300, 1000};
  };
  build();
  h.context().mouse.pos = {50, 40};
  auto &state = area->get<ti::HasTextAreaState>();
  state.cursor_position = 0;
  state.scroll_offset_y = 0.f;
  state.last_scroll_cursor_position.reset();
  build();
  const auto frame = [&](float dy) {
    input::reset_wheel_routing();
    testing::input_injector::set_mouse_wheel(0, dy);
    build();
    HandleScrollInput<Action> route;
    route.once(0.f);
    route.context = &h.context();
    route.for_each_with(*outer, outer->get<UIComponent>(),
                        outer->get<HasScrollView>(), 1.f / 60.f);
    route.after(1.f / 60.f);
  };
  frame(-1);
  CHECK(state.scroll_offset_y > 0.f);
  CHECK_APPROX(outer->get<HasScrollView>().scroll_target.y, 0.f);
  state.scroll_offset_y = 100000.f;
  frame(0);
  const float end = state.scroll_offset_y;
  frame(-1);
  CHECK_APPROX(state.scroll_offset_y, end);
  CHECK(outer->get<HasScrollView>().scroll_target.y > 0.f);
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  input::reset_wheel_routing();
}

TEST(styled_markup_keeps_italics_and_tracking_is_inherited) {
  const auto runs = parse_styled_text(
      "a [ITALIC]b [BOLD]c[/BOLD][/ITALIC] d", Color{255, 255, 255, 255});
  CHECK(runs.size() == 4);
  if (runs.size() == 4) {
    CHECK(!runs[0].italic && runs[1].italic && runs[2].italic);
    CHECK(runs[2].weight == colors::FontWeight::Bold && !runs[3].italic);
  }
  ComponentConfig parent;
  parent.with_letter_spacing_em(0.1f).with_tabular_numbers()
      .without_text_focus_border();
  const auto child = ComponentConfig::inherit_from(parent);
  CHECK(child.letter_spacing_em == 0.1f && child.tabular_numbers == true);
  CHECK(child.text_focus_border.has_value());
}

int main() { return ui_test::run_registered_tests("text controls seam"); }
