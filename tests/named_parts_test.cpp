// named_parts_test.cpp
// Drawn indicators and debug-name prefixes on the composites that draw their
// own pieces: radio ring/dot/dash, toggle track/knob, the checkbox and menu
// check, and the dropdown chevron.
//
// Defaults are the constants these widgets hardcoded, so the unstyled cases
// assert those exact numbers rather than merely that something rendered.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/disclosure.h>
#include <afterhours/src/plugins/ui/menu.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static Entity *find_ent(ImmTestHarness &h, const std::string &name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}
static int count_named(ImmTestHarness &h, const std::string &name) {
  int n = 0;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      n++;
  return n;
}
static bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

TEST(unstyled_radio_keeps_the_ring_it_always_had) {
  ImmTestHarness h;
  const std::array<std::string_view, 3> labels{"A", "B", "C"};
  size_t selected = 1;
  h.begin_frame();
  radio_group(h.context(), mk(h.root(), 0), labels, selected,
              ComponentConfig{}.with_size({pixels(300), pixels(48)}));
  h.layout_only();
  auto *ring = h.find("radio_ring_1");
  auto *dot = h.find("radio_dot_1");
  auto *dash = h.find("radio_dash_0");
  auto *label = h.find("radio_label_1");
  CHECK(ring && dot && dash && label);
  if (!ring || !dot || !dash || !label) return;
  CHECK_APPROX(ring->rect().width, 24.f);
  CHECK_APPROX(dot->rect().width, 14.f);
  CHECK_APPROX(dot->rect().x - ring->rect().x, 5.f);
  CHECK_APPROX(label->rect().width, 150.f);
  CHECK(count_named(h, "radio_ring_1") == 1);
}

TEST(radio_style_sizes_recolours_and_the_row_follows_a_tall_ring) {
  ImmTestHarness h;
  const std::array<std::string_view, 2> labels{"Balanced", "Detailed"};
  size_t selected = 1;
  const Color gold{216, 164, 65, 255};
  h.begin_frame();
  radio_group(
      h.context(), mk(h.root(), 0), labels, selected,
      ComponentConfig{}
          .with_size({pixels(330), pixels(40)})
          .with_debug_name_prefix("quality")
          .with_custom_text_color(Color{200, 210, 230, 255})
          .with_radio_style(RadioStyle{.ring_size = 64,
                                       .dot_size = 20,
                                       .border_width = 3,
                                       .label_gap = 18,
                                       .label_width = 220,
                                       .ring_selected = gold,
                                       .dot = gold,
                                       .ring_background = Color{22, 25, 34, 255}}));
  h.layout_only();
  auto *ring = h.find("quality/radio_ring_1");
  auto *dot = h.find("quality/radio_dot_1");
  auto *row = h.find("quality/radio_1");
  auto *label = h.find("quality/radio_label_1");
  CHECK(ring && dot && row && label);
  CHECK(find_ent(h, "radio_ring_1") == nullptr);
  if (!ring || !dot || !row || !label) return;
  CHECK_APPROX(ring->rect().width, 64.f);
  CHECK_APPROX(dot->rect().width, 20.f);
  CHECK_APPROX(dot->rect().x - ring->rect().x, 22.f);
  CHECK_APPROX(dot->rect().y - ring->rect().y, 22.f);
  // A ring taller than the asked-for row grows the row instead of escaping.
  CHECK(row->rect().height >= 64.f);
  CHECK_APPROX(label->rect().x - (ring->rect().x + ring->rect().width), 18.f);
  CHECK_APPROX(label->rect().width, 220.f);
  CHECK(same(find_ent(h, "quality/radio_dot_1")->get<HasColor>().color(), gold));
  CHECK(same(find_ent(h, "quality/radio_ring_1")->get<HasBorder>().border.top.color,
             gold));
  CHECK_APPROX(find_ent(h, "quality/radio_ring_1")
                   ->get<HasBorder>().border.top.thickness.value, 3.f);
}

TEST(a_delicate_ring_keeps_its_touch_target_and_a_huge_dot_clamps) {
  ImmTestHarness h;
  const std::array<std::string_view, 1> labels{"A"};
  size_t selected = 0;
  h.begin_frame();
  radio_group(h.context(), mk(h.root(), 0), labels, selected,
              ComponentConfig{}
                  .with_size({pixels(300), pixels(20)})
                  .with_radio_style(RadioStyle{.ring_size = 12, .dot_size = 90}));
  h.layout_only();
  CHECK_APPROX(h.find("radio_ring_0")->rect().width, 12.f);
  CHECK_APPROX(h.find("radio_dot_0")->rect().width, 12.f);
  CHECK(h.find("radio_0")->rect().height >= MIN_TOUCH_TARGET);
}

TEST(two_groups_stop_owning_the_same_ring) {
  ImmTestHarness h;
  const std::array<std::string_view, 2> a{"A", "B"};
  const std::array<std::string_view, 2> b{"C", "D"};
  size_t sa = 0, sb = 1;
  h.begin_frame();
  auto left = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}.with_size({pixels(300), pixels(200)})
                      .with_absolute_position(0, 0));
  auto right = div(h.context(), mk(h.root(), 1),
                   ComponentConfig{}.with_size({pixels(300), pixels(200)})
                       .with_absolute_position(320, 0));
  radio_group(h.context(), mk(left.ent(), 0), a, sa,
              ComponentConfig{}.with_size({pixels(280), pixels(48)})
                  .with_debug_name_prefix("quality"));
  radio_group(h.context(), mk(right.ent(), 0), b, sb,
              ComponentConfig{}.with_size({pixels(280), pixels(48)})
                  .with_debug_name_prefix("view"));
  h.layout_only();
  for (const char *n : {"quality/radio_tray", "quality/radio_ring_1",
                        "quality/radio_label_0", "view/radio_tray",
                        "view/radio_dot_1", "view/radio_dash_0"})
    CHECK(count_named(h, n) == 1);
}

TEST(toggle_style_sizes_the_track_and_the_knob_still_travels) {
  for (bool on : {false, true}) {
    ImmTestHarness h;
    bool value = on;
    motion::set_instant(true);
    h.begin_frame();
    toggle_switch(h.context(), mk(h.root(), 0), value,
                  ComponentConfig{}
                      .with_label("Sea fog")
                      .with_size({pixels(300), pixels(56)})
                      .with_debug_name_prefix("fog")
                      .with_toggle_style(ToggleStyle{.track_width = 76,
                                                     .track_height = 38,
                                                     .padding = 5,
                                                     .track_on = Color{216, 164, 65, 255},
                                                     .knob = Color{28, 24, 20, 255}}));
    h.layout_only();
    motion::set_instant(false);
    auto *track = h.find("fog/toggle_track");
    auto *knob = h.find("fog/toggle_knob");
    CHECK(track && knob && h.find("fog/toggle_label"));
    if (!track || !knob) return;
    CHECK_APPROX(track->rect().width, 76.f);
    CHECK_APPROX(track->rect().height, 38.f);
    CHECK_APPROX(knob->rect().width, 28.f);
    CHECK_APPROX(knob->rect().y - track->rect().y, 5.f);
    CHECK_APPROX(knob->rect().x - track->rect().x, on ? 43.f : 5.f);
    CHECK(same(find_ent(h, "fog/toggle_knob")->get<HasColor>().color(),
               Color{28, 24, 20, 255}));
    if (on)
      CHECK(same(find_ent(h, "fog/toggle_track")->get<HasColor>().color(),
                 Color{216, 164, 65, 255}));
  }
}

TEST(an_oversized_knob_fits_the_track_instead_of_travelling_backwards) {
  ImmTestHarness h;
  bool value = true;
  h.begin_frame();
  toggle_switch(h.context(), mk(h.root(), 0), value,
                ComponentConfig{}.with_size({pixels(200), pixels(48)})
                    .with_toggle_style(ToggleStyle{.knob_size = 200.f}));
  h.layout_only();
  auto *track = h.find("toggle_track");
  auto *knob = h.find("toggle_knob");
  CHECK(track && knob);
  if (track && knob) {
    CHECK_APPROX(knob->rect().width, 28.f);
    CHECK(knob->rect().x >= track->rect().x);
    CHECK(knob->rect().x + knob->rect().width <=
          track->rect().x + track->rect().width + 1.f);
  }
}

static void check_mark(bool batched) {
  ImmTestHarness h;
  bool value = true;
  h.begin_frame();
  checkbox(h.context(), mk(h.root(), 0), value,
           ComponentConfig{}
               .with_size({pixels(52), pixels(52)})
               .with_text_inset(0)
               .with_debug_name_prefix("grid")
               .with_checkbox_mark_style(CheckboxMarkStyle{
                   .size_fraction = .8f,
                   .thickness = 5.f,
                   .color = Color{216, 164, 65, 255}}));
  if (batched) h.render_batched(); else h.render();
  auto lines = h.drawn("line");
  CHECK(lines.size() == 2);
  if (lines.size() != 2) return;
  auto *box = h.find("grid/checkbox_indicator");
  CHECK(box != nullptr);
  if (!box) return;
  // 80% of 52, centred: the stroke starts a fifth into the mark.
  const float size = 52.f * .8f;
  CHECK_APPROX(lines[0].rect.x, box->rect().x + (52.f - size) / 2.f + size * .2f);
  CHECK(same(lines[0].color, Color{216, 164, 65, 255}));
  CHECK(same(lines[1].color, Color{216, 164, 65, 255}));
}
TEST(checkbox_mark_style_immediate) { check_mark(false); }
TEST(checkbox_mark_style_batched) { check_mark(true); }

TEST(a_text_indicator_still_wins_over_the_drawn_mark) {
  ImmTestHarness h;
  bool value = true;
  h.begin_frame();
  checkbox(h.context(), mk(h.root(), 0), value,
           ComponentConfig{}
               .with_size({pixels(52), pixels(52)})
               .with_checkbox_indicators("yes", "no")
               .with_checkbox_mark_style(CheckboxMarkStyle{.thickness = 9.f}));
  h.render();
  CHECK(h.drawn("line").empty());
}

TEST(checkbox_group_rows_carry_the_prefix_and_the_mark) {
  ImmTestHarness h;
  std::bitset<3> values;
  values.set(1);
  const std::array<std::string_view, 3> labels{"A", "B", "C"};
  h.begin_frame();
  checkbox_group(h.context(), mk(h.root(), 0), values, labels, {-1, -1},
                 ComponentConfig{}
                     .with_size({pixels(240), pixels(44)})
                     .with_debug_name_prefix("layers")
                     .with_checkbox_mark_style(
                         CheckboxMarkStyle{.color = Color{9, 200, 90, 255}}));
  h.layout_only();
  for (const char *n : {"layers/0", "layers/1/checkbox_indicator",
                        "layers/1/checkbox_label", "layers/2/checkbox_indicator"})
    CHECK(count_named(h, n) == 1);
  auto *on = find_ent(h, "layers/1/checkbox_indicator");
  CHECK(on && on->has<HasCheckboxMark>());
  if (on && on->has<HasCheckboxMark>())
    CHECK(same(on->get<HasCheckboxMark>().color.value_or(Color{}),
               Color{9, 200, 90, 255}));
}

static void check_chevron(bool batched) {
  ImmTestHarness h;
  std::vector<std::string> options{"Harbour", "Open sea"};
  size_t selected = 0;
  h.begin_frame();
  dropdown(h.context(), mk(h.root(), 0), options, selected,
           ComponentConfig{}
               .with_size({pixels(280), pixels(54)})
               .with_debug_name_prefix("view")
               .with_dropdown_chevron(ChevronStyle{.size = 18,
                                                   .thickness = 3,
                                                   .color = Color{216, 164, 65, 255},
                                                   .inset = 16}));
  if (batched) h.render_batched(); else h.render();
  auto *trigger = h.find("view/dropdown_trigger");
  auto *chevron = h.find("view/dropdown_chevron");
  CHECK(trigger && chevron);
  if (!trigger || !chevron) return;
  // The label stops carrying the indicator as punctuation.
  CHECK(find_ent(h, "view/dropdown_trigger")->get<HasLabel>().label == "Harbour");
  CHECK_APPROX(chevron->rect().width, 18.f);
  // Inside the trigger's padding, on its trailing side, and centred on it
  // whatever height layout gave the trigger.
  CHECK(chevron->rect().x > trigger->rect().x + trigger->rect().width / 2.f);
  CHECK(chevron->rect().x + chevron->rect().width <
        trigger->rect().x + trigger->rect().width);
  CHECK_APPROX(chevron->rect().y + chevron->rect().height / 2.f,
               trigger->rect().y + trigger->rect().height / 2.f);
  int gold_lines = 0;
  for (const auto &l : h.drawn("line"))
    if (same(l.color, Color{216, 164, 65, 255})) gold_lines++;
  CHECK(gold_lines == 2);
}
TEST(drawn_dropdown_chevron_immediate) { check_chevron(false); }
TEST(drawn_dropdown_chevron_batched) { check_chevron(true); }

TEST(the_text_dropdown_indicator_is_still_the_default) {
  ImmTestHarness h;
  std::vector<std::string> options{"Harbour", "Open sea"};
  size_t selected = 0;
  h.begin_frame();
  dropdown(h.context(), mk(h.root(), 0), options, selected,
           ComponentConfig{}.with_size({pixels(280), pixels(54)}));
  h.layout_only();
  CHECK(find_ent(h, "dropdown_chevron") == nullptr);
  auto *trigger = find_ent(h, "option 1"); // legacy name without a prefix
  CHECK(trigger != nullptr);
  if (trigger) CHECK(trigger->get<HasLabel>().label == "Harbour v");
}

TEST(menu_and_disclosure_take_the_same_prefix) {
  ImmTestHarness h;
  h.begin_frame();
  disclosure(h.context(), mk(h.root(), 0), "Advanced",
             [](Entity &) {}, DisclosureConfig{.default_expanded = true},
             ComponentConfig{}.with_size({pixels(300), children()})
                 .with_debug_name_prefix("adv"));
  bool open = true;
  const std::vector<MenuItem> items{MenuItem::check("Word wrap", true),
                                    MenuItem::radio("Dark", true)};
  context_menu(h.context(), mk(h.root(), 1), items, Vector2Type{40, 200},
               open,
               ComponentConfig{}
                   .with_size({pixels(200), pixels(32)})
                   .with_debug_name_prefix("view")
                   .with_checkbox_mark_style(CheckboxMarkStyle{
                       .size_fraction = .7f, .color = Color{216, 164, 65, 255}}));
  h.layout_only();
  for (const char *n : {"adv/disclosure_header", "adv/disclosure_chevron",
                        "adv/disclosure_body", "view/menu_list",
                        "view/menu_item_0", "view/menu_mark_0", "view/menu_mark_1"})
    CHECK(count_named(h, n) == 1);
}

TEST(styles_and_prefix_survive_an_override_merge) {
  // ComponentConfig's merge list is hand-written; a field that isn't in it
  // is silently dropped for anything with a registered styling default.
  ComponentConfig base;
  base.apply_overrides_from(
      ComponentConfig{}
          .with_debug_name_prefix("quality")
          .with_radio_style(RadioStyle{.ring_size = 36})
          .with_toggle_style(ToggleStyle{.track_width = 76})
          .with_checkbox_mark_style(CheckboxMarkStyle{.thickness = 5.f})
          .with_dropdown_chevron(ChevronStyle{.size = 18}));
  CHECK(base.debug_name_prefix == "quality");
  CHECK(base.radio_style && base.radio_style->ring_size == 36.f);
  CHECK(base.toggle_style && base.toggle_style->track_width == 76.f);
  CHECK(base.checkbox_mark_style && base.checkbox_mark_style->thickness == 5.f);
  CHECK(base.dropdown_chevron && base.dropdown_chevron->size == 18.f);
  CHECK(base.part_name("radio_ring_1") == "quality/radio_ring_1");
  CHECK(ComponentConfig{}.part_name("radio_ring_1") == "radio_ring_1");
}

int main() { return ui_test::run_registered_tests("named parts"); }
