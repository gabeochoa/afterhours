// UIContextCore and the action port behind UIContext<InputAction>.
//
// The port is the part that can quietly change a game. pressed() consumes,
// so a frame's answers computed up front would hand one MenuBack to every
// widget that asked and eat arrows for widgets that never held focus. These
// cases pin when a call consumes, what a short circuit leaves behind, and
// what an enum that is sparse, aliased or missing half the vocabulary does.
//
// Compiled as itself here and again against the static library by
// tests/compiled_ui_check.py, which requires the same output from both.

#include "ui_test_harness.h"

#include <array>
#include <type_traits>

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;

namespace {

// A game's enum, not the library's: its own actions, out of order, with
// gaps, and none of the text names.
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

// Arrows and nothing to tab with. process_tabbing nests WidgetDown under
// WidgetNext, so this enum's arrows were never tabbing's to eat.
enum struct ArrowsOnly {
  None = 0,
  WidgetDown = 7,
  WidgetUp = 11,
  MenuBack = 13,
};

// The library's names as aliases of the game's own, which a magic_enum name
// lookup cannot see at all.
enum struct Aliased {
  None = 0,
  Escape = 9,
  MenuBack = Escape,
  Tab = 15,
  WidgetNext = Tab,
  WidgetDown = 21,
};

enum struct NothingButNone { None };

struct FakeContext {
  using value_type = GameAction;
};

static_assert(!std::is_base_of_v<BaseComponent, UIContextCore>,
              "a core that could be added would get a component id of its "
              "own, beside the context an app registered");
static_assert(std::is_base_of_v<UIContextCore, UIContext<GameAction>>);
static_assert(std::is_final_v<UIContext<GameAction>>);
static_assert(imm::HasUIContext<UIContext<GameAction>>);
static_assert(!imm::HasUIContext<UIContextCore>);
static_assert(!imm::HasUIContext<FakeContext>,
              "having a value_type is not being a context");
static_assert(!imm::HasUIContext<int>);

template <typename InputAction> UIContext<InputAction> screen_context() {
  UIContext<InputAction> ctx;
  ctx.screen_width = 800;
  ctx.screen_height = 600;
  return ctx;
}

template <typename InputAction>
std::array<EntityID, 3> build_buttons(ImmTestHarness &h,
                                      UIContext<InputAction> &ctx) {
  using namespace imm;
  h.begin_frame();
  std::array<EntityID, 3> ids{};
  for (int i = 0; i < 3; i++)
    ids[static_cast<size_t>(i)] =
        button(ctx, mk(h.root(), i), ComponentConfig{}).ent().id;
  h.layout_only();
  return ids;
}

template <typename InputAction> size_t action_index(InputAction action) {
  return magic_enum::enum_index<InputAction>(action).value();
}

} // namespace

TEST(the_shell_is_the_component_and_the_core_is_its_base) {
  ImmTestHarness h;
  Entity &entity = h.coll.createEntity();
  auto &ctx = entity.addComponent<UIContext<GameAction>>();
  h.coll.registerSingleton<UIContext<GameAction>>(entity);

  CHECK(entity.has<UIContext<GameAction>>());
  CHECK(entity.has_child_of<UIContext<GameAction>>());
  CHECK(h.coll.get_singleton_cmp<UIContext<GameAction>>() == &ctx);
  CHECK(&ctx.core() == static_cast<UIContextCore *>(&ctx));

  // One object, not a copy kept in step: focus written through the core is
  // the focus the systems read off the shell.
  ctx.core().set_focus(41, FocusSource::Explicit);
  CHECK(ctx.focus_id == 41);
  CHECK(ctx.has_interacted);
  ctx.hot_id = 7;
  CHECK(ctx.core().is_hot(7));
  const UIContext<GameAction> &read_only = ctx;
  CHECK(&read_only.core() == &ctx.core());
}

TEST(a_sparse_custom_enum_tabs_and_consumes_what_it_used) {
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  const auto ids = build_buttons(h, ctx);
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({ids[0], ids[1], ids[2]}));

  ctx.set_focus(ids[0]);
  ctx.last_action = GameAction::WidgetNext;
  ctx.process_tabbing(ids[0]);
  CHECK(ctx.has_focus(ids[1]));
  CHECK(ctx.last_action == GameAction::None);
  CHECK(ctx.last_processed == ids[0]);

  // Arrows tab too, through the same compiled body.
  ctx.last_action = GameAction::WidgetDown;
  ctx.process_tabbing(ids[1]);
  CHECK(ctx.has_focus(ids[2]));
  CHECK(ctx.last_action == GameAction::None);

  // WidgetMod held reverses it, and the held bit is spent doing so.
  ctx.all_actions[action_index(GameAction::WidgetMod)] = true;
  ctx.last_action = GameAction::WidgetNext;
  ctx.process_tabbing(ids[2]);
  CHECK(ctx.has_focus(ids[1]));
  CHECK(!ctx.all_actions[action_index(GameAction::WidgetMod)]);

  // A widget that does not hold focus consumes nothing, however many of
  // them the tabbing system walks past.
  ctx.last_action = GameAction::WidgetNext;
  ctx.process_tabbing(ids[0]);
  ctx.process_tabbing(ids[2]);
  CHECK(ctx.last_action == GameAction::WidgetNext);
  CHECK(ctx.has_focus(ids[1]));
}

TEST(the_port_answers_when_asked_and_only_then) {
  auto ctx = screen_context<GameAction>();
  UIActionPort actions = ctx.action_port();
  CHECK(actions.has(UIAction::MenuBack));
  CHECK(actions.has(UIAction::WidgetMod));

  ctx.last_action = GameAction::MenuBack;
  // Making the port read nothing, and a branch that never reaches the
  // question leaves the action for whoever asks next.
  CHECK(ctx.last_action == GameAction::MenuBack);
  const bool inside = false;
  CHECK(!(inside && actions.pressed(UIAction::MenuBack)));
  CHECK(ctx.last_action == GameAction::MenuBack);

  CHECK(actions.pressed(UIAction::MenuBack));
  CHECK(!actions.pressed(UIAction::MenuBack));
  CHECK(!ctx.pressed(GameAction::MenuBack));

  // An action set after the port was made is still the shell's, because the
  // port points at it rather than holding a frame's answers.
  ctx.last_action = GameAction::WidgetPress;
  CHECK(actions.pressed(UIAction::WidgetPress));
}

TEST(pressed_or_repeat_spends_the_press_before_the_repeat) {
  auto ctx = screen_context<GameAction>();
  UIActionPort actions = ctx.action_port();
  const size_t up = action_index(GameAction::WidgetUp);

  ctx.last_action = GameAction::WidgetUp;
  ctx.all_actions_repeat[up] = true;
  CHECK(actions.pressed_or_repeat(UIAction::WidgetUp));
  CHECK(ctx.last_action == GameAction::None);
  CHECK(ctx.all_actions_repeat[up]);
  CHECK(actions.pressed_or_repeat(UIAction::WidgetUp));
  CHECK(!ctx.all_actions_repeat[up]);
  CHECK(!actions.pressed_or_repeat(UIAction::WidgetUp));

  ctx.all_actions[up] = true;
  CHECK(actions.is_held_down(UIAction::WidgetUp));
  CHECK(!actions.is_held_down(UIAction::WidgetUp));
}

TEST(pressed_exact_leaves_a_press_whose_modifiers_moved) {
  auto ctx = screen_context<GameAction>();
  UIActionPort actions = ctx.action_port();

  ctx.last_action = GameAction::WidgetPress;
  ctx.last_action_modifiers = 2;
  CHECK(!actions.pressed_exact(UIAction::WidgetPress));
  CHECK(ctx.last_action == GameAction::WidgetPress);

  ctx.last_action_modifiers = 0;
  CHECK(actions.pressed_exact(UIAction::WidgetPress));
  CHECK(ctx.last_action == GameAction::None);
}

TEST(an_enum_without_tab_keeps_its_arrows) {
  ImmTestHarness h;
  auto ctx = screen_context<ArrowsOnly>();
  const auto ids = build_buttons(h, ctx);
  UIActionPort actions = ctx.action_port();
  CHECK(!actions.has(UIAction::WidgetNext));
  CHECK(!actions.has(UIAction::WidgetBack));
  CHECK(!actions.has(UIAction::WidgetMod));
  CHECK(actions.has(UIAction::WidgetDown));

  ctx.set_focus(ids[0]);
  ctx.last_action = ArrowsOnly::WidgetDown;
  ctx.process_tabbing(ids[0]);
  CHECK(ctx.has_focus(ids[0]));
  CHECK(ctx.last_action == ArrowsOnly::WidgetDown);

  ctx.last_action = ArrowsOnly::WidgetUp;
  ctx.process_tabbing(ids[0]);
  CHECK(ctx.has_focus(ids[0]));
  CHECK(ctx.last_action == ArrowsOnly::WidgetUp);

  // Forward navigation on its own was never nested that way: an app that
  // does not grab initial focus still gets it from the first arrow.
  ctx.focus_id = ctx.ROOT;
  ctx.grab_initial_focus = false;
  ctx.last_action = ArrowsOnly::WidgetDown;
  ctx.try_to_grab(ids[1]);
  CHECK(ctx.has_focus(ids[1]));
  CHECK(ctx.last_action == ArrowsOnly::None);
}

TEST(aliased_names_answer_as_the_enumerator_they_alias) {
  auto ctx = screen_context<Aliased>();
  UIActionPort actions = ctx.action_port();
  CHECK(actions.has(UIAction::MenuBack));
  CHECK(actions.has(UIAction::WidgetNext));
  CHECK(!actions.has(UIAction::WidgetBack));

  ctx.last_action = Aliased::Escape;
  CHECK(actions.pressed(UIAction::MenuBack));
  CHECK(ctx.last_action == Aliased::None);

  ctx.last_action = Aliased::Tab;
  CHECK(actions.pressed(UIAction::WidgetNext));
}

TEST(an_enum_with_no_ui_actions_and_an_empty_port_answer_no) {
  ImmTestHarness h;
  auto ctx = screen_context<NothingButNone>();
  const auto ids = build_buttons(h, ctx);
  UIActionPort actions = ctx.action_port();
  CHECK(!actions.has(UIAction::WidgetNext));
  CHECK(!actions.pressed(UIAction::MenuBack));
  CHECK(!actions.pressed_or_repeat(UIAction::WidgetUp));
  CHECK(!actions.is_held_down(UIAction::WidgetMod));

  ctx.set_focus(ids[0]);
  ctx.process_tabbing(ids[0]);
  CHECK(ctx.has_focus(ids[0]));
  CHECK(ctx.last_processed == ids[0]);

  UIActionPort none;
  CHECK(!none.has(UIAction::WidgetNext));
  CHECK(!none.pressed(UIAction::WidgetNext));
  ctx.core().process_tabbing(ids[0], none);
  CHECK(ctx.has_focus(ids[0]));
}

TEST(shortcuts_walk_the_core_and_clear_the_shell) {
  using namespace imm;
  ImmTestHarness h;
  auto ctx = screen_context<GameAction>();
  int calls = 0;
  h.begin_frame();
  auto outer =
      div(ctx, mk(h.root(), 0),
          ComponentConfig{}.with_shortcut(GameAction::Jump, [&](Entity &) {
            calls++;
            return true;
          }));
  auto control = button(ctx, mk(outer.ent(), 0), ComponentConfig{});
  h.layout_only();
  ctx.set_focus(control.ent().id);

  // Nobody's shortcut: the action stays for the app, bits and all.
  ctx.last_action = GameAction::Fire;
  ctx.all_actions[action_index(GameAction::Fire)] = true;
  CHECK(!ctx.dispatch_focused_shortcut(GameAction::Fire));
  CHECK(ctx.last_action == GameAction::Fire);
  CHECK(ctx.all_actions[action_index(GameAction::Fire)]);
  CHECK(calls == 0);

  // The ancestor takes it, and only the shell can clear what it took.
  ctx.last_action = GameAction::Jump;
  ctx.last_action_modifiers = 4;
  ctx.all_actions[action_index(GameAction::Jump)] = true;
  ctx.all_actions_repeat[action_index(GameAction::Jump)] = true;
  CHECK(ctx.dispatch_focused_shortcut(GameAction::Jump));
  CHECK(calls == 1);
  CHECK(ctx.last_action == GameAction::None);
  CHECK(ctx.last_action_modifiers == 0);
  CHECK(!ctx.all_actions[action_index(GameAction::Jump)]);
  CHECK(!ctx.all_actions_repeat[action_index(GameAction::Jump)]);

  CHECK(!ctx.dispatch_focused_shortcut(GameAction::None));
  CHECK(calls == 1);
}

TEST(reset_core_is_not_reset) {
  auto ctx = screen_context<GameAction>();
  ctx.set_focus(12, FocusSource::Explicit);
  ctx.add_input_gate("modal", [](EntityID) { return false; });
  ctx.last_action = GameAction::Jump;
  ctx.all_actions[action_index(GameAction::Jump)] = true;

  ctx.core().reset_core();
  CHECK(ctx.focus_id == ctx.ROOT);
  CHECK(ctx.input_gates.empty());
  CHECK(!ctx.has_interacted);
  CHECK(ctx.last_action == GameAction::Jump);

  ctx.set_focus(12, FocusSource::Explicit);
  ctx.reset();
  CHECK(ctx.focus_id == ctx.ROOT);
  CHECK(ctx.last_action == GameAction::None);
  CHECK(ctx.all_actions.none());
  CHECK(ctx.all_actions_repeat.none());
}

TEST(core_work_that_never_named_the_enum) {
  auto ctx = screen_context<GameAction>();
  std::vector<int> ran;
  ctx.defer([&] { ran.push_back(1); });
  ctx.defer([&] {
    ran.push_back(2);
    ctx.defer([&] { ran.push_back(3); });
  });
  ctx.run_deferred();
  CHECK(ran == std::vector<int>({1, 2}));
  ctx.run_deferred();
  CHECK(ran == std::vector<int>({1, 2, 3}));

  ctx.add_input_gate("modal", [](EntityID id) { return id != 4; });
  ctx.add_input_gate("modal", [](EntityID id) { return id != 5; });
  CHECK(ctx.input_gates.size() == 1);
  CHECK(ctx.is_input_allowed(4));
  CHECK(!ctx.is_input_allowed(5));
  ctx.remove_input_gate("modal");
  CHECK(ctx.is_input_allowed(5));

  // The default source_location is the caller's, not the compiled body's.
  ctx.set_focus(9, FocusSource::Pointer);
  CHECK(ctx.focus_origin().find("ui_context_core_test.cpp") !=
        std::string::npos);
  CHECK(!ctx.focus_visible());
  CHECK(ctx.selected_text().empty());
  CHECK(ctx.entity_by_debug_name("nothing built this") == ctx.ROOT);
}

int main() { return ui_test::run_registered_tests("ui context core tests"); }
