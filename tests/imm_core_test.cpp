// Immediate-mode widgets over UIContextCore.
//
// What can go wrong here is not a widget drawing differently, which their
// own suites already pin. It is a signature that stopped deducing, a
// default that moved, a container that used to be accepted and is not, a
// callback that can no longer see the typed context it captured, and a
// MenuBack consumed by a widget that was closed, or twice, or not at all.
//
// Compiled as itself here and again against the static library by
// tests/compiled_ui_check.py, which requires the same output from both.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/disclosure.h>
#include <afterhours/src/plugins/ui/grid.h>
#include <afterhours/src/plugins/ui/line_chart.h>
#include <afterhours/src/plugins/ui/menu.h>
#include <afterhours/src/plugins/ui/prompt_bar.h>
#include <afterhours/src/plugins/ui/setting_row.h>
#include <afterhours/src/plugins/ui/settings_presets.h>
#include <afterhours/src/plugins/ui/tree_view.h>
#include <afterhours/src/plugins/ui/ui_decorators.h>

#include <array>
#include <bitset>
#include <deque>
#include <list>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

enum struct GameAction {
  None = 0,
  Jump = 3,
  MenuBack = 5,
  WidgetPress = 8,
  WidgetDown = 11,
  WidgetUp = 13,
  WidgetLeft = 17,
  WidgetRight = 19,
  WidgetBack = 23,
  WidgetNext = 29,
  WidgetMod = 31,
  Fire = 113,
};

// A second game, so one unit can show both shells reaching the same bodies
// and neither seeing the other's focus.
enum struct OtherAction {
  None,
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetLeft,
  WidgetRight,
  WidgetUp,
  WidgetDown,
  MenuBack,
};

template <typename InputAction> UIContext<InputAction> screen_context() {
  UIContext<InputAction> ctx;
  ctx.screen_width = 800;
  ctx.screen_height = 600;
  return ctx;
}

int count_named(const std::string &prefix) {
  int n = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name().rfind(prefix, 0) == 0)
      n++;
  return n;
}

} // namespace

TEST(a_closed_dropdown_leaves_menu_back_and_an_open_one_spends_it) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  std::vector<std::string> options{"First", "Second"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(ctx, mk(h.root(), 0), options, selected,
                    ComponentConfig{}.with_size({pixels(200), pixels(40)}));
  };

  h.begin_frame();
  ctx.last_action = GameAction::MenuBack;
  auto holder = emit();
  h.layout_only();
  CHECK(ctx.last_action == GameAction::MenuBack);
  CHECK(!holder.ent().get<HasDropdownState>().on);

  ctx.last_action = GameAction::None;
  holder.ent().get<HasDropdownState>().on = true;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(holder.ent().get<HasDropdownState>().on);

  // Escape and an outside press in the same frame. The
  // press is asked first, so it is spent rather than left to close
  // whatever is under the dropdown as well.
  h.begin_frame();
  ctx.mouse.pos = {1000.f, 700.f};
  ctx.mouse.just_pressed = true;
  ctx.last_action = GameAction::MenuBack;
  emit();
  CHECK(!holder.ent().get<HasDropdownState>().on);
  CHECK(ctx.last_action == GameAction::None);
  CHECK(selected == 0);
}

TEST(a_menu_only_spends_menu_back_from_inside) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  auto trigger =
      button(ctx, mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  ctx.set_focus(trigger.ent().id);
  bool open = true;
  std::deque<MenuItem> items{MenuItem{"Open", "Cmd+O", false, false},
                             MenuItem::sep(),
                             MenuItem{"Quit", "", false, true}};
  auto emit = [&] {
    return context_menu(
        ctx, mk(h.root(), 0), items, Vector2Type{100, 100}, open,
        ComponentConfig{}.with_size(ComponentSize{pixels(180), pixels(28)}));
  };
  emit();
  h.layout_only();
  CHECK(open);
  CHECK(h.find("menu_list") != nullptr);

  // Focus genuinely elsewhere dismisses it, but the press was never the
  // menu's and stays for whoever holds focus.
  ctx.set_focus(h.root().id);
  ctx.last_action = GameAction::MenuBack;
  h.begin_frame();
  emit();
  CHECK(!open);
  CHECK(ctx.last_action == GameAction::MenuBack);

  open = true;
  ctx.last_action = GameAction::None;
  ctx.set_focus(trigger.ent().id);
  h.begin_frame();
  emit();
  h.layout_only();
  ctx.last_action = GameAction::MenuBack;
  h.begin_frame();
  emit();
  CHECK(!open);
  CHECK(ctx.last_action == GameAction::None);
  CHECK(ctx.focus_id == trigger.ent().id);
}

TEST(containers_a_game_actually_has) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  h.begin_frame();
  auto root = vstack(ctx, mk(h.root(), 0),
                     ComponentConfig{}.with_size({pixels(800), pixels(600)}));

  // Names in four shapes, none of them copied into a list of views first.
  std::array<std::string_view, 3> views{"Day", "Week", "Month"};
  std::deque<std::string> deque{"Low", "High"};
  std::list<std::string> listed{"One", "Two", "Three"};
  std::array<const char *, 2> raw{"A", "B"};
  size_t segment = 1;
  segmented_control(ctx, mk(root.ent(), 0), views, segment,
                    ComponentConfig{}.with_size({pixels(300), pixels(40)}));
  size_t tab = 2;
  tab_container(ctx, mk(root.ent(), 1), listed, tab,
                ComponentConfig{}.with_size({pixels(300), pixels(48)}));
  size_t quality = 0;
  dropdown<std::deque<std::string>>(
      ctx, mk(root.ent(), 2), deque, quality,
      ComponentConfig{}.with_size({pixels(200), pixels(40)}));
  button_group(ctx, mk(root.ent(), 3), raw,
               ComponentConfig{}
                   .with_size({pixels(300), pixels(40)})
                   .with_flex_direction(FlexDirection::Row));
  size_t page = 0;
  pagination(ctx, mk(root.ent(), 4), deque, page,
             ComponentConfig{}.with_size({pixels(400), pixels(40)}));
  size_t nav = 1;
  navigation_bar(ctx, mk(root.ent(), 5), views, nav,
                 ComponentConfig{}.with_size({pixels(300), pixels(40)}));
  size_t step = 0;
  stepper(ctx, mk(root.ent(), 6), listed, step,
          ComponentConfig{}.with_size({pixels(300), pixels(40)}));
  h.layout_only();

  CHECK(segment == 1);
  CHECK(tab == 2);
  CHECK(quality == 0);
  CHECK(nav == 1);
  CHECK(h.find("tab_2") != nullptr);
  CHECK(count_named("segmented_control_segment_") == 3);
  CHECK(h.find("stepper_value") != nullptr);

  // A temporary container outlives the call it was made for.
  h.begin_frame();
  bool open = false;
  context_menu(ctx, mk(h.root(), 7),
               std::vector<MenuItem>{MenuItem{"Open", "", false, false}},
               Vector2Type{10, 10}, open);
  CHECK(!open);
}

TEST(state_keeps_the_first_options_and_syncs_a_new_count) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  std::vector<std::string> options{"First", "Second"};
  size_t selected = 0;
  auto emit = [&] {
    return dropdown(ctx, mk(h.root(), 0), options, selected,
                    ComponentConfig{}.with_size({pixels(200), pixels(40)}));
  };
  auto holder = emit();
  options = {"Renamed", "Also renamed"};
  h.begin_frame();
  emit();
  // The copy in state is the first build's, as it was when init_state made
  // it. What the widget draws is the caller's list, borrowed.
  CHECK(holder.ent().get<HasDropdownState>().options ==
        std::vector<std::string>({"First", "Second"}));

  std::vector<std::string> pages{"One"};
  size_t page = 0;
  auto bar = [&] { return navigation_bar(ctx, mk(h.root(), 1), pages, page); };
  h.begin_frame();
  auto navigation = bar();
  pages = {"One", "Two", "Three"};
  page = 2;
  h.begin_frame();
  bar();
  CHECK(navigation.ent().get<HasNavigationBarState>().options.size() == 3);
  CHECK(page == 2);
}

TEST(signatures_defaults_and_deduction) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  h.begin_frame();

  auto [title, main, status] =
      vsplit(ctx, mk(h.root(), 0), {pixels(30), expand(1), pixels(30)});
  auto [sidebar, content] = hsplit<2>(
      ctx, mk(main.ent(), 0), {pixels(200), expand(1)}, ComponentConfig{});
  title.restyle(ctx,
                ComponentConfig{}.with_custom_background(ctx.theme.accent));
  label(ctx, mk(title.ent(), 0), "Settings");
  label_muted(ctx, mk(status.ent(), 0), "Ready");
  button(ctx, mk(sidebar.ent(), 0), "Apply");
  spacer(ctx, mk(sidebar.ent(), 1));
  separator(ctx, mk(sidebar.ent(), 2));
  divider_line(ctx, mk(sidebar.ent(), 3), Axis::X);

  bool music = true;
  bool vsync = false;
  float volume = 0.5f;
  int stars = 3;
  int count = 4;
  checkbox(ctx, mk(content.ent(), 0), music);
  toggle_switch(ctx, mk(content.ent(), 1), vsync);
  slider(ctx, mk(content.ent(), 2), volume);
  progress_bar(ctx, mk(content.ent(), 3), volume);
  circular_progress(ctx, mk(content.ent(), 4), volume);
  rating(ctx, mk(content.ent(), 5), stars);
  integer_stepper(ctx, mk(content.ent(), 6), count, 0, 10);
  alert(ctx, mk(content.ent(), 7), "Saved");
  value_pill(ctx, mk(content.ent(), 8), "50%");

  std::bitset<3> chosen{0b101};
  auto group =
      checkbox_group<3>(ctx, mk(content.ent(), 9), chosen,
                        std::array<std::string_view, 3>{"A", "B", "C"});
  CHECK(group.as<unsigned long>() == 0b101);
  std::bitset<2> unlabelled{};
  checkbox_group(ctx, mk(content.ent(), 10), unlabelled);
  size_t radio = 1;
  radio_group(ctx, mk(content.ent(), 11),
              std::array<std::string_view, 2>{"Light", "Dark"}, radio);
  CHECK(radio == 1);

  const std::deque<texture_manager::Rectangle> frames{
      texture_manager::Rectangle{0, 0, 20, 20},
      texture_manager::Rectangle{20, 0, 20, 20}};
  icon_row(ctx, mk(content.ent(), 12), texture_manager::Texture{}, frames);
  image(ctx, mk(content.ent(), 13));
  sprite(ctx, mk(content.ent(), 14), texture_manager::Texture{});
  line(ctx, mk(content.ent(), 15), {0, 0}, {1, 1}, ctx.theme.font);
  tray(ctx, mk(content.ent(), 16));
  decorative_frame(ctx, mk(content.ent(), 17));
  h.coll.merge_entity_arrays();

  CHECK(music && !vsync);
  CHECK(stars == 3 && count == 4);
  CHECK(count_named("icon_row_item_") == 2);
  CHECK(title.ent().has<HasColor>());
}

TEST(callbacks_still_see_the_typed_context_they_captured) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  h.begin_frame();
  int rows = 0;
  int keyed_rows = 0;
  int measured = 0;

  // The row callback captures the shell and builds with it, which is the
  // whole reason the virtual list is still a template.
  virtual_list(
      ctx, mk(h.root(), 0), 100, 26.f,
      [&](size_t i, Entity &row) {
        rows++;
        div(ctx, mk(row, 0), ComponentConfig{}.with_label(std::to_string(i)));
        if (ctx.pressed(GameAction::Jump))
          rows += 1000;
      },
      ComponentConfig{}.with_size({pixels(300), pixels(200)}));
  virtual_list(
      ctx, mk(h.root(), 1), 20,
      [&](size_t i) {
        measured++;
        return i % 2 ? 30.f : 20.f;
      },
      [&](size_t, Entity &) {},
      ComponentConfig{}.with_size({pixels(300), pixels(200)}));
  virtual_list_keyed(
      ctx, mk(h.root(), 2), 20, 26.f, [](size_t i) { return i * 7; },
      [&](size_t, Entity &) { keyed_rows++; },
      ComponentConfig{}.with_size({pixels(300), pixels(200)}));
  virtual_list_keyed(
      ctx, mk(h.root(), 3), 20, [](size_t i) { return i * 7; },
      [](size_t) { return 24.f; }, [&](size_t, Entity &) { keyed_rows++; },
      ComponentConfig{}.with_size({pixels(300), pixels(200)}));

  bool body_built = false;
  disclosure(
      ctx, mk(h.root(), 4), "Advanced",
      [&](Entity &body) {
        body_built = true;
        button(ctx, mk(body, 0), "Reset");
      },
      DisclosureConfig{.default_expanded = true});
  h.coll.merge_entity_arrays();

  CHECK(rows > 0 && rows < 100);
  CHECK(measured > 0);
  CHECK(keyed_rows > 0);
  CHECK(body_built);
}

TEST(the_rest_of_the_imm_headers) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  h.begin_frame();
  auto root = vstack(ctx, mk(h.root(), 0),
                     ComponentConfig{}.with_size({pixels(800), pixels(600)}));

  auto table =
      grid(ctx, mk(root.ent(), 0), GridConfig{}.with_rows(2).with_cols(3),
           ComponentConfig{}.with_size({pixels(300), pixels(80)}));
  grid_cell(ctx, table, 1, 2, ComponentConfig{}.with_label("cell"));
  prompt_bar(ctx, mk(root.ent(), 1),
             {PromptItem{"Esc", "Back"}, PromptItem{"Tab", "Next"}});
  std::vector<PromptItem> prompts{PromptItem{"Q", "Quit"}};
  prompt_bar(ctx, mk(root.ent(), 2), std::span<const PromptItem>(prompts));
  keycap(ctx, mk(root.ent(), 3), "Esc");
  line_chart(ctx, mk(root.ent(), 4),
             {ChartSeries{"ms", {{0, 1}, {1, 3}, {2, 2}}, ctx.theme.font}},
             LineChartOptions{},
             ComponentConfig{}.with_size({pixels(300), pixels(120)}));

  bool music = true;
  float volume = 0.5f;
  int count = 2;
  size_t quality = 1;
  std::vector<std::string> options{"Low", "High"};
  setting_row_toggle(ctx, mk(root.ent(), 5), "Music", music);
  setting_row_slider(ctx, mk(root.ent(), 6), "Volume", volume);
  setting_row_integer(ctx, mk(root.ent(), 7), "Players", count, 1, 4);
  setting_row_stepper(ctx, mk(root.ent(), 8), "Quality", quality, options);
  setting_row_dropdown(ctx, mk(root.ent(), 9), "Quality", quality, options);
  setting_row_display(ctx, mk(root.ent(), 10), "Version", "1.0");
  setting_row(ctx, mk(root.ent(), 11),
              SettingRowConfig{}.with_label("Direct").with_control_type(
                  SettingRowControlType::Slider),
              &volume);

  struct Values {
    int quality = 0;
    bool operator==(const Values &) const = default;
  };
  Values values{1};
  settings_preset_stepper(ctx, mk(root.ent(), 12), values,
                          std::vector<SettingsPreset<Values>>{
                              {"Low", Values{0}}, {"High", Values{1}}});

  std::vector<TreeNode<std::string>> roots{
      {"root", {{"child", {}, true}}, false}};
  TreeViewConfig<std::string> view;
  view.get_label = [](const std::string &s) { return s; };
  view.get_id = [](const std::string &s) { return s; };
  tree_view(ctx, mk(root.ent(), 13), roots, view,
            ComponentConfig{}.with_size({pixels(300), pixels(100)}));

  auto panel = div(ctx, mk(root.ent(), 14),
                   ComponentConfig{}.with_size({pixels(200), pixels(80)}));
  h.coll.merge_entity_arrays();
  panel.decorate(with_brackets(ctx, ctx.theme.accent));
  panel.decorate(with_grid_bg(ctx, 32.0f, ctx.theme.font_muted));
  panel.decorate(with_quote(ctx));
  h.coll.merge_entity_arrays();

  CHECK(music && count == 2 && quality == 1);
  CHECK(values.quality == 1);
  CHECK(h.find("grid_cell") != nullptr);
  CHECK(count_named("prompt_item_") >= 2);
  CHECK(count_named("tree_row") >= 1);
}

TEST(two_host_enums_one_set_of_bodies) {
  const auto screen = [](auto &ctx, ImmTestHarness &h) {
    h.begin_frame();
    auto root = vstack(ctx, mk(h.root(), 0),
                       ComponentConfig{}.with_size({pixels(800), pixels(600)}));
    label(ctx, mk(root.ent(), 0), "Settings");
    auto apply = button(ctx, mk(root.ent(), 1), "Apply");
    std::vector<std::string> options{"Low", "High"};
    size_t quality = 1;
    dropdown(ctx, mk(root.ent(), 2), options, quality,
             ComponentConfig{}.with_size({pixels(200), pixels(40)}));
    h.layout_only();
    return apply.ent().id;
  };

  {
    ImmTestHarness first;
    auto game = screen_context<GameAction>();
    const EntityID game_apply = screen(game, first);
    game.set_focus(game_apply);
    CHECK(first.find("dropdown_options_tray") == nullptr);
    CHECK(count_named("option 1") == 1);
  }
  {
    ImmTestHarness second;
    auto other = screen_context<OtherAction>();
    screen(other, second);
    CHECK(other.focus_id == other.ROOT);
    CHECK(count_named("option 1") == 1);
  }
}

TEST(explicit_templates_and_function_pointers) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  h.begin_frame();
  // The invented context parameter is still there to name, and the typed
  // spelling is still the one a function pointer finds.
  div<UIContext<GameAction>>(ctx, mk(h.root(), 0));
  ElementResult (*build)(UIContext<GameAction> &, EntityParent,
                         ComponentConfig) = &imm::div;
  build(ctx, mk(h.root(), 1), ComponentConfig{});
  h.coll.merge_entity_arrays();
  CHECK(ctx.focus_id == ctx.ROOT);
}

TEST(the_core_is_callable_by_name) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  h.begin_frame();
  auto root = div(ctx.core(), mk(h.root(), 0), ComponentConfig{});
  label(ctx.core(), mk(root.ent(), 0), "Core");
  bool open = false;
  popover(ctx.core(), ctx.action_port(), mk(root.ent(), 1), {0, 0, 100, 30},
          open);
  h.layout_only();
  CHECK(!open);
  CHECK(ctx.focus_id == ctx.ROOT);
}

int main() { return ui_test::run_registered_tests("imm core tests"); }
