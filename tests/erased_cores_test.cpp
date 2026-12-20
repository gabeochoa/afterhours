// Lite item 47: unused template parameters erased, and the bodies behind
// them written once. These pin what an erasure can quietly get wrong: an
// action command reaching the wrong context, a transition vector copied
// at registration and then mutated, a settings log line or a throwing
// serializer, a hook that observes the state it is leaving, and the
// spellings that used to be refused, like an int transition action.

#include "ui_test_harness.h"

#include <afterhours/src/bitset_utils.h>
#include <afterhours/src/plugins/app_states.h>
#include <afterhours/src/plugins/e2e_testing/ui_commands.h>
#include <afterhours/src/plugins/pathfinding.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <istream>
#include <stdexcept>
#include <string>
#include <vector>

struct CoreTestJson {
  std::string text;
  std::string dump(int) const { return text; }
  friend std::istream &operator>>(std::istream &in, CoreTestJson &value) {
    return in >> value.text;
  }
};

#define JSON_TYPE CoreTestJson
#include <afterhours/src/plugins/settings.h>

using namespace afterhours;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;

namespace {

PendingE2ECommand pending_for(std::string name,
                              std::vector<std::string> args) {
  PendingE2ECommand pending;
  pending.name = std::move(name);
  pending.args = std::move(args);
  return pending;
}

template <typename Action> void reset_context_singleton() {
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<ui::UIContext<Action>>());
}

enum struct SecondAction {
  None,
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetUp,
  WidgetDown,
  WidgetLeft,
  WidgetRight,
  TextBackspace,
  TextDelete,
  TextHome,
  TextEnd,
  TextSelectAll,
  TextCopy,
  TextCut,
  TextPaste,
  TextUndo,
  TextRedo,
  TextSelectLeft,
  TextSelectRight,
  TextWordLeft,
  TextWordRight,
  TextDeleteWordBack,
  TextDeleteWordForward,
  MenuBack,
  Jump,
};

input::InputCollector &collector() {
  if (!EntityHelper::has_singleton<input::InputCollector>()) {
    Entity &entity = EntityHelper::createPermanentEntity();
    entity.addComponent<input::InputCollector>();
    EntityHelper::registerSingleton<input::InputCollector>(entity);
  }
  return *EntityHelper::get_singleton_cmp<input::InputCollector>();
}

void press_action(int action) {
  collector().inputs_pressed.clear();
  collector().inputs_pressed.push_back(input::ActionDone(
      input::DeviceMedium::Keyboard, 0, action, 1.f, 0.f));
}

} // namespace

TEST(action_commands_reach_the_context_they_were_registered_for) {
  ImmTestHarness h;
  reset_context_singleton<ui_test::TestInputAction>();
  EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  const auto port = ui_commands::ui_context_port<ui_test::TestInputAction>();

  auto action = pending_for("action", {"WidgetPress"});
  ui_commands::HandleActionCommand{port}.for_each_with(h.root(), action, 0.f);
  CHECK(action.is_consumed());
  CHECK(h.context().last_action == ui_test::TestInputAction::None);
  h.context().run_deferred();
  CHECK(h.context().last_action == ui_test::TestInputAction::WidgetPress);

  auto unknown = pending_for("action", {"Jump"});
  ui_commands::HandleActionCommand{port}.for_each_with(h.root(), unknown, 0.f);
  CHECK(unknown.error_message.find("Unknown action: Jump") !=
        std::string::npos);
  CHECK(unknown.error_message.find("Valid actions: None") !=
        std::string::npos);

  auto hold = pending_for("hold", {"WidgetDown"});
  ui_commands::HandleHoldActionCommand{port}.for_each_with(h.root(), hold,
                                                            0.f);
  CHECK(hold.is_consumed());
  CHECK(h.context().is_held_down(ui_test::TestInputAction::WidgetDown));

  auto hold_again = pending_for("hold", {"WidgetDown"});
  ui_commands::HandleHoldActionCommand{port}.for_each_with(h.root(),
                                                            hold_again, 0.f);
  auto release = pending_for("release", {"WidgetDown"});
  ui_commands::HandleReleaseActionCommand{port}.for_each_with(h.root(),
                                                               release, 0.f);
  CHECK(release.is_consumed());
  CHECK(!h.context().is_held_down(ui_test::TestInputAction::WidgetDown));

  auto bad_hold = pending_for("hold", {"Jump"});
  ui_commands::HandleHoldActionCommand{port}.for_each_with(h.root(), bad_hold,
                                                            0.f);
  CHECK(!bad_hold.error_message.empty());

  // A command with no port reports the missing context it always did,
  // rather than finding whichever singleton happens to be registered.
  auto no_port = pending_for("expect_no_focus", {});
  ui_commands::HandleExpectNoFocusCommand{}.for_each_with(h.root(), no_port,
                                                           0.f);
  CHECK(no_port.error_message == "UIContext not found");
  reset_context_singleton<ui_test::TestInputAction>();
}

TEST(two_action_enums_register_the_same_commands) {
  SystemManager first;
  SystemManager second;
  ui_commands::register_ui_commands<ui_test::TestInputAction>(first);
  ui_commands::register_ui_commands<SecondAction>(second);
  CHECK(first.update_systems_.size() == second.update_systems_.size());
  CHECK(first.update_systems_.size() > 30);

  // And the second enum's own action is the one its port parses.
  ImmTestHarness h;
  Entity &entity = h.coll.createEntity();
  auto &ctx = entity.addComponent<ui::UIContext<SecondAction>>();
  reset_context_singleton<SecondAction>();
  EntityHelper::registerSingleton<ui::UIContext<SecondAction>>(entity);
  auto jump = pending_for("action", {"Jump"});
  ui_commands::HandleActionCommand{ui_commands::ui_context_port<SecondAction>()}
      .for_each_with(h.root(), jump, 0.f);
  CHECK(jump.is_consumed());
  ctx.run_deferred();
  CHECK(ctx.last_action == SecondAction::Jump);
  reset_context_singleton<SecondAction>();
}

TEST(focus_commands_go_through_the_port) {
  ImmTestHarness h;
  reset_context_singleton<ui_test::TestInputAction>();
  EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  const auto port = ui_commands::ui_context_port<ui_test::TestInputAction>();
  h.begin_frame();
  auto box = ui::imm::div(h.context(), ui::imm::mk(h.root(), 0),
                          ui::imm::ComponentConfig{}
                              .with_size({ui::pixels(200), ui::pixels(40)})
                              .with_label("box")
                              .with_debug_name("box"));
  h.layout_only();

  auto focus = pending_for("focus_ui", {"box"});
  ui_commands::HandleFocusUICommand{port}.for_each_with(h.root(), focus, 0.f);
  CHECK(focus.is_consumed());
  CHECK(h.context().focus_id == box.ent().id);

  auto expected = pending_for("expect_focused", {"box"});
  ui_commands::HandleExpectFocusedCommand{port}.for_each_with(h.root(),
                                                               expected, 0.f);
  CHECK(expected.is_consumed() && expected.error_message.empty());

  auto dump = pending_for("dump_focus", {});
  ui_commands::HandleDumpFocusCommand{port}.for_each_with(h.root(), dump, 0.f);
  CHECK(dump.is_consumed());

  CHECK(ui_commands::find_component_center("box").has_value());
  CHECK(ui_commands::find_component_with_text("box").has_value());
  CHECK(!ui_commands::find_component_center("nope").has_value());
  reset_context_singleton<ui_test::TestInputAction>();
}

TEST(multi_click_is_a_count_rather_than_a_type) {
  ui_commands::multi_click_ui_detail::reset();
  CHECK(std::string(ui_commands::HandleMultiClickUICommand{2}.name_for()) ==
        "double_click_ui");
  CHECK(std::string(ui_commands::HandleMultiClickUICommand{3}.name_for()) ==
        "triple_click_ui");

  ImmTestHarness h;
  auto wrong = pending_for("double_click_ui", {"box"});
  ui_commands::HandleMultiClickUICommand{3}.for_each_with(h.root(), wrong,
                                                           0.f);
  CHECK(!wrong.is_consumed() && wrong.error_message.empty());
}

TEST(one_action_check_for_every_backend_spelling) {
  using Chord = input::KeyChord;
  struct Held {
    int calls = 0;
    bool operator()(int key) {
      calls++;
      return key == keys::LEFT_SUPER || key == 'B';
    }
  };
  Held held;
  auto no_buttons = [](input::GamepadID, input::GamepadButton) { return 0.f; };
  auto no_axes = [](input::GamepadID, input::GamepadAxisWithDir) {
    return 0.f;
  };
  const input::ValidInputs chord = {
      input::AnyInput{Chord{'B', Chord::MOD_SUPER}}};
  const auto hit =
      input::check_single_action_impl(0, chord, held, no_buttons, no_axes);
  CHECK(hit.value == 1.f && hit.matched_key == 'B');
  CHECK(hit.matched_explicit);
  // By value in the shell, as it always was, so the copy was asked.
  CHECK(held.calls == 0);

  // A button and an axis in the same binding, strongest wins, and the
  // activity records both.
  const input::ValidInputs pad = {
      input::AnyInput{input::GamepadButton{7}},
      input::AnyInput{input::GamepadAxisWithDir{2, 1}}};
  const auto strongest = input::check_single_action_core(
      0, pad, [](int) { return false; },
      [](input::GamepadID, input::GamepadButton) { return 0.5f; },
      [](input::GamepadID, input::GamepadAxisWithDir) { return 0.9f; },
      [](int) { return false; });
  CHECK(strongest.value == 0.9f);
  CHECK(strongest.activity.gamepad_button);
  CHECK(strongest.activity.gamepad_axes == (1 << 2));

  enum class Act { Walk = 3, Jump = 9 };
  collector().inputs = {input::ActionDone(input::DeviceMedium::Keyboard, 0,
                                          3, 1.f, 0.f)};
  collector().inputs_pressed = {input::ActionDone(
      input::DeviceMedium::Keyboard, 0, 9, 1.f, 0.f)};
  collector().inputs_cancelled = {input::ActionDone(
      input::DeviceMedium::Keyboard, 0, 3, 1.f, 0.f)};
  CHECK(input::is_held(Act::Walk) && input::is_held_id(3));
  CHECK(input::is_pressed(Act::Jump) && !input::is_pressed(Act::Walk));
  CHECK(input::is_cancelled(Act::Walk) && !input::is_cancelled_id(9));
  collector().inputs.clear();
  collector().inputs_pressed.clear();
  collector().inputs_cancelled.clear();
}

TEST(layered_mappings_do_not_need_their_enums_to_merge) {
  enum class Layer { Walking, Drawing };
  enum class Screen { Map, Inventory };
  using Mapping = std::map<int, input::ValidInputs>;
  const Mapping walking{{1, {input::AnyInput{input::KeyChord{'W'}}}},
                        {2, {input::AnyInput{input::KeyChord{'E'}}}}};
  const Mapping drawing{{3, {input::AnyInput{input::KeyChord{'E'}}}}};

  ProvidesLayeredInputMapping<Layer> layers(
      {{Layer::Walking, walking}, {Layer::Drawing, drawing}},
      Layer::Walking);
  CHECK(layers.get_bindings(2).size() == 1);
  CHECK(layers.open_overlay(Layer::Drawing));
  // The overlay borrowed E, so walking keeps W and loses its E action.
  CHECK(layers.effective_bindings(1).size() == 1);
  CHECK(layers.effective_bindings(2).empty());
  CHECK(layers.effective_bindings(3).size() == 1);
  layers.close_overlay();
  CHECK(layers.effective_bindings(2).size() == 1);

  // Two layer enums, two shells, one collector body.
  SystemManager first;
  SystemManager second;
  layered_input<Layer>::register_update_systems(first);
  layered_input<Screen>::register_update_systems(second);
  CHECK(first.update_systems_.size() == 1);
  CHECK(second.update_systems_.size() == 1);
}

TEST(app_state_hooks_observe_the_state_they_are_leaving) {
  enum class Sparse { Low = -5, High = 100000 };
  app_states::State<Sparse> state{Sparse::Low};
  std::vector<std::string> log;
  state.on_exit([&](Sparse s) {
    log.push_back(s == Sparse::Low && state.is(Sparse::Low) ? "exit low"
                                                             : "exit bad");
  });
  state.on_enter([&](Sparse s) {
    log.push_back(s == Sparse::High && state.is(Sparse::High) ? "enter high"
                                                               : "enter bad");
  });
  CHECK(state.set(Sparse::High));
  CHECK((log == std::vector<std::string>{"exit low", "enter high"}));
  CHECK(!state.set(Sparse::High));
  CHECK(state.current() == Sparse::High);

  app_states::State<int> counted{2};
  CHECK(counted.set(-7) && counted.current() == -7);

  // Not an enum and not an integer, so it keeps the template.
  app_states::State<std::string> named{std::string("menu")};
  int entered = 0;
  named.on_enter([&](const std::string &) { entered++; });
  CHECK(named.set("game") && named.is("game") && entered == 1);

  CHECK(app_states::run_if(app_states::in_state(state, Sparse::High)));
  CHECK(app_states::run_if([](float dt) { return dt > 0.f; }, 0.016f));
  CHECK(!app_states::run_if([] { return false; }));
}

TEST(transitions_read_the_vector_a_caller_can_still_mutate) {
  enum class App { Menu, Game, Pause };
  enum class Act { Start = 4, Toggle = 8 };
  Entity &entity = EntityHelper::createPermanentEntity();
  app_states::add_singleton_components<App>(entity, App::Menu);
  auto *has_state =
      EntityHelper::get_singleton_cmp<app_states::HasState<App>>();
  CHECK(has_state != nullptr);

  app_states::TransitionSystem<App, Act> system(
      {{App::Menu, Act::Start, App::Game}});
  press_action(8);
  system.once(0.f);
  CHECK(has_state->state.is(App::Menu));
  press_action(4);
  system.once(0.f);
  CHECK(has_state->state.is(App::Game));

  // Added after construction, so an erased copy taken at registration
  // would never see it.
  system.transitions.push_back({App::Game, Act::Toggle, App::Pause});
  press_action(8);
  system.once(0.f);
  CHECK(has_state->state.is(App::Pause));

  // An int action, which is what AppStatesPlugin defaults to.
  app_states::TransitionSystem<App, int> by_int({{App::Pause, 4, App::Menu}});
  press_action(4);
  by_int.once(0.f);
  CHECK(has_state->state.is(App::Menu));
  collector().inputs_pressed.clear();
}

namespace {

struct SettingsA {
  std::string value;
  bool fail = false;
  json to_json() const {
    if (fail) throw std::runtime_error("serialization failure");
    return {value};
  }
  static SettingsA from_json(const json &j) { return {j.text, false}; }
  std::string to_string() const {
    if (fail) throw std::runtime_error("serialization failure");
    return value;
  }
  static SettingsA from_string(const std::string &text) {
    return {text, false};
  }
};

struct SettingsB {
  int volume = 0;
  json to_json() const { return {std::to_string(volume)}; }
  static SettingsB from_json(const json &j) { return {std::stoi(j.text)}; }
  std::string to_string() const { return std::to_string(volume); }
  static SettingsB from_string(const std::string &text) {
    return {std::stoi(text)};
  }
};

std::filesystem::path settings_dir() {
  auto dir = std::filesystem::temp_directory_path() /
             ("afterhours-erased-cores-" +
              std::to_string(
                  std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directories(dir);
  return dir;
}

} // namespace

TEST(settings_io_is_one_body_for_every_type_and_format) {
  namespace fs = std::filesystem;
  const auto dir = settings_dir();

  settings::ProvidesSettings<SettingsA> a{SettingsA{"loud"}, "a.txt"};
  CHECK(settings::save_to_raw_string(&a, dir / "a.txt"));
  settings::ProvidesSettings<SettingsA> a_back;
  CHECK(settings::load_from_raw_string(&a_back, dir / "a.txt"));
  CHECK(a_back.data.value == "loud");
  CHECK(settings::save_to_json(&a, dir / "a.json"));
  a_back.data.value = "stale";
  CHECK(settings::load_from_json(&a_back, dir / "a.json"));
  CHECK(a_back.data.value == "loud");

  settings::ProvidesSettings<SettingsB> b{SettingsB{80}, "b.txt"};
  CHECK(settings::save_to_raw_string(&b, dir / "b.txt"));
  settings::ProvidesSettings<SettingsB> b_back;
  CHECK(settings::load_from_raw_string(&b_back, dir / "b.txt"));
  CHECK(b_back.data.volume == 80);

  // A throwing serializer and a missing file are failures, not escapes,
  // and the last good file survives the first.
  a.data = {"new", true};
  CHECK(!settings::save_to_json(&a, dir / "a.json"));
  CHECK(!settings::save_to_raw_string(&a, dir / "a.txt"));
  std::ifstream kept(dir / "a.txt");
  CHECK(std::string((std::istreambuf_iterator<char>(kept)),
                    std::istreambuf_iterator<char>()) == "loud");
  CHECK(!settings::load_from_raw_string(&a_back, dir / "missing.txt"));

  // Through the plugin spellings, with the directory made for it.
  settings::set_path_override(dir / "nested");
  settings::init<SettingsB>("erased_cores", "b.txt");
  settings::get_data<SettingsB>().volume = 12;
  int changes = 0;
  settings::register_on_change<SettingsB>(
      [&](const SettingsB &) { changes++; });
  settings::get_provider<SettingsB>()->trigger_callbacks();
  CHECK(changes == 1);
  CHECK(settings::save<SettingsB>());
  CHECK(fs::exists(dir / "nested" / "b.txt"));
  settings::get_data<SettingsB>().volume = 0;
  CHECK(settings::load<SettingsB>());
  CHECK(settings::get_data<SettingsB>().volume == 12);
  settings::clear_path_override();
  fs::remove_all(dir);
}

TEST(synchronous_callbacks_are_borrowed_not_owned) {
  int created = 0;
  for (int i = 0; i < 3; i++) {
    EntityHelper::createEntity();
    created++;
  }
  EntityHelper::merge_entity_arrays();
  int seen = 0;
  EntityHelper::forEachEntity([&](Entity &) {
    seen++;
    return EntityHelper::NormalFlow;
  });
  CHECK(seen >= created);
  int stopped = 0;
  EntityHelper::forEachEntity([&](Entity &) {
    stopped++;
    return stopped == 2 ? EntityHelper::Break : EntityHelper::NormalFlow;
  });
  CHECK(stopped == 2);

  std::vector<size_t> bits;
  bitset_utils::for_each_enabled_bit(std::bitset<9>(0b100100010),
                                     [&](size_t i) {
                                       bits.push_back(i);
                                       return bitset_utils::ForEachFlow::
                                           NormalFlow;
                                     });
  CHECK((bits == std::vector<size_t>{1, 5, 8}));
  bits.clear();
  bitset_utils::for_each_enabled_bit(std::bitset<4>(0b1111), [&](size_t i) {
    bits.push_back(i);
    return bitset_utils::ForEachFlow::Break;
  });
  CHECK(bits.size() == 1);

  using Vec2 = pathfinding::Vec2;
  const auto walkable = [](Vec2 p) { return p.x >= 0.f && p.y >= 0.f; };
  const auto neighbours = [](Vec2 p) {
    return std::vector<Vec2>{{p.x + 1, p.y}, {p.x, p.y + 1},
                             {p.x - 1, p.y}, {p.x, p.y - 1}};
  };
  const auto distance = [](Vec2 a, Vec2 b) {
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
  };
  const auto astar = pathfinding::find_path_astar(
      Vec2{0, 0}, Vec2{3, 2}, walkable, neighbours, distance);
  CHECK(!astar.empty());
  CHECK(astar.back().x == 3.f && astar.back().y == 2.f);
  const auto bfs = pathfinding::find_path_bfs(Vec2{0, 0}, Vec2{3, 2},
                                              walkable, neighbours, distance);
  CHECK(!bfs.empty());
}

TEST(init_state_and_hooks_keep_their_lambda) {
  ImmTestHarness h;
  struct Local : BaseComponent {
    int value = 0;
    explicit Local(int v = 0) : value(v) {}
  };
  int calls = 0;
  auto &first = ui::imm::init_state<Local>(
      h.root(),
      [&](auto &local) {
        calls++;
        local.value += 1;
      },
      10);
  CHECK(first.value == 11 && calls == 1);
  auto &again = ui::imm::init_state<Local>(
      h.root(),
      [&](auto &local) {
        calls++;
        local.value += 1;
      },
      99);
  CHECK(&again == &first);
  CHECK(again.value == 12 && calls == 2);

  int hooks = 0;
  void *seen_ctx = nullptr;
  ui::imm::register_init_hook(
      [&](void *ctx, Entity &, const ui::imm::ComponentConfig &) {
        hooks++;
        seen_ctx = ctx;
      });
  ui::imm::ComponentConfig config;
  ui::imm::run_init_hooks(h.context(), h.root(), config);
  CHECK(hooks == 1);
  CHECK(seen_ctx == static_cast<void *>(&h.context()));
  ui::imm::init_hooks().clear();
}

TEST(dirty_walk_is_plain_recursion) {
  ImmTestHarness h;
  h.begin_frame();
  auto parent = ui::imm::div(
      h.context(), ui::imm::mk(h.root(), 0),
      ui::imm::ComponentConfig{}.with_size(
          {ui::pixels(300), ui::pixels(200)}));
  auto child = ui::imm::div(
      h.context(), ui::imm::mk(parent.ent(), 0),
      ui::imm::ComponentConfig{}.with_size(
          {ui::pixels(100), ui::pixels(40)}));
  h.layout_only();
  parent.cmp().size_dirty = false;
  child.cmp().size_dirty = true;
  std::vector<ui::UIComponent *> dirty;
  ui::detail::collect_dirty_components(parent.cmp(), dirty);
  CHECK(dirty.size() == 1 && dirty[0] == &child.cmp());
  ui::detail::clear_size_dirty(parent.cmp());
  CHECK(!child.cmp().size_dirty);
}

int main() { return ui_test::run_registered_tests("erased cores"); }
