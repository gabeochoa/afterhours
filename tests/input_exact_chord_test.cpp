#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/input_binding_codec.h>
#include "input_raylib_unused_stubs.h"

#include <array>
#include <cstdio>
#include <set>
#include <vector>

namespace {
std::array<bool, 512> key_down{};
std::array<bool, 512> key_pressed{};
}  // namespace

namespace raylib {
Vector2 GetMouseDelta() { return {0.f, 0.f}; }
bool IsGamepadAvailable(int) { return false; }
bool IsKeyPressed(int key) {
  return key >= 0 && key < 512 && key_pressed[key];
}
bool IsKeyPressedRepeat(int key) { return IsKeyPressed(key); }
bool IsKeyDown(int key) { return key >= 0 && key < 512 && key_down[key]; }
bool IsMouseButtonDown(int) { return false; }
bool IsGamepadButtonPressed(int, int) { return false; }
bool IsGamepadButtonDown(int, int) { return false; }
float GetGamepadAxisMovement(int, int) { return 0.f; }
}  // namespace raylib

using namespace afterhours;
using Chord = input::KeyChord;

static int tests_run = 0;
static int tests_passed = 0;
static void check(bool cond, const char *expr, const char *file, int line) {
  tests_run++;
  if (cond)
    tests_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (%s:%d)\n", expr, file, line);
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

static int key_for(uint8_t bit) {
  return bit == Chord::MOD_SHIFT  ? keys::LEFT_SHIFT
         : bit == Chord::MOD_CTRL ? keys::LEFT_CONTROL
         : bit == Chord::MOD_ALT  ? keys::LEFT_ALT
                                  : keys::LEFT_SUPER;
}

static std::set<int> down_for(uint8_t mods, int key = 0) {
  std::set<int> down;
  for (uint8_t bit : {Chord::MOD_SHIFT, Chord::MOD_CTRL, Chord::MOD_ALT,
                      Chord::MOD_SUPER})
    if (mods & bit) down.insert(key_for(bit));
  if (key) down.insert(key);
  return down;
}

static bool matches(const Chord &chord, uint8_t current) {
  const auto down = down_for(current, chord.key);
  const auto result = input::check_single_action_impl(
      0, input::ValidInputs{input::AnyInput{chord}},
      [&](int key) { return down.contains(key); },
      [](input::GamepadID, input::GamepadButton) { return 0.f; },
      [](input::GamepadID, input::GamepadAxisWithDir) { return 0.f; });
  return result.value > 0.f;
}

void test_the_whole_truth_table() {
  for (int current = 0; current < 16; current++) {
    const auto mods = static_cast<uint8_t>(current);
    CHECK(matches(Chord{keys::TAB}, mods));
    CHECK(matches(Chord{keys::TAB, Chord::MOD_CTRL}, mods) ==
          ((mods & Chord::MOD_CTRL) == Chord::MOD_CTRL));
    CHECK(matches(Chord{keys::TAB, 0}, mods)); // subset of nothing
    CHECK(matches(Chord::exactly(keys::TAB), mods) == (mods == 0));
    CHECK(matches(Chord::exactly(keys::TAB, Chord::MOD_CTRL), mods) ==
          (mods == Chord::MOD_CTRL));
    CHECK(matches(Chord::exactly(keys::LEFT,
                                  static_cast<uint8_t>(Chord::MOD_SUPER |
                                                       Chord::MOD_ALT)),
                  mods) ==
          (mods == (Chord::MOD_SUPER | Chord::MOD_ALT)));
  }
  const auto down = down_for(0);
  const auto result = input::check_single_action_impl(
      0, input::ValidInputs{input::AnyInput{Chord::exactly(keys::TAB)}},
      [&](int key) { return down.contains(key); },
      [](input::GamepadID, input::GamepadButton) { return 0.f; },
      [](input::GamepadID, input::GamepadAxisWithDir) { return 0.f; });
  CHECK(result.value == 0.f);
}

void test_exactly_reads_as_explicit() {
  const auto none = Chord::exactly(keys::TAB);
  CHECK(none.has_explicit_modifiers);
  CHECK(none.required_modifiers == 0);
  CHECK(none.modifier_match == input::ModifierMatch::Exact);
  CHECK(Chord{keys::TAB}.modifier_match == input::ModifierMatch::Any);
  CHECK((Chord{keys::TAB, Chord::MOD_CTRL}.modifier_match == input::ModifierMatch::Subset));
  CHECK(!(none == Chord{keys::TAB}));
  CHECK((!(none == Chord{keys::TAB, 0})));
  Chord by_hand{keys::TAB};
  by_hand.required_modifiers = Chord::MOD_CTRL;
  by_hand.has_explicit_modifiers = true;
  CHECK(matches(by_hand, Chord::MOD_CTRL | Chord::MOD_ALT));
  CHECK(!matches(by_hand, Chord::MOD_ALT));
}

enum Action { Focus, NextTab, Home, WordLeft, Cycle, Undo, Redo, Type };

static input::ActionDone done(Action action, const Chord &chord) {
  return input::ActionDone(input::DeviceMedium::Keyboard, 0,
                           static_cast<int>(action), 1.f, 0.f, chord.key,
                           chord.required_modifiers,
                           chord.has_explicit_modifiers, chord.modifier_match);
}
static bool fired(const std::vector<input::ActionDone> &actions,
                  Action action) {
  for (const auto &d : actions)
    if (d.action == action) return true;
  return false;
}

static std::vector<input::ActionDone> collect(
    const std::vector<std::pair<Action, Chord>> &bindings, uint8_t current,
    int key) {
  std::vector<input::ActionDone> actions;
  for (const auto &[action, chord] : bindings)
    if (chord.key == key && matches(chord, current))
      actions.push_back(done(action, chord));
  input::suppress_permissive_duplicates(actions);
  return actions;
}

void test_acceptance_and_suppression() {
  const std::vector<std::pair<Action, Chord>> tab = {
      {Focus, Chord{keys::TAB}},
      {NextTab, Chord::exactly(keys::TAB, Chord::MOD_CTRL)}};
  auto ctrl = collect(tab, Chord::MOD_CTRL, keys::TAB);
  CHECK(fired(ctrl, NextTab) && !fired(ctrl, Focus));
  auto bare = collect(tab, 0, keys::TAB);
  CHECK(fired(bare, Focus) && !fired(bare, NextTab));
  auto both = collect(tab, Chord::MOD_CTRL | Chord::MOD_SHIFT, keys::TAB);
  CHECK(fired(both, Focus) && !fired(both, NextTab));

  CHECK(!matches(Chord::exactly(keys::LEFT, Chord::MOD_SUPER),
                 Chord::MOD_SUPER | Chord::MOD_ALT));

  const std::vector<std::pair<Action, Chord>> ring = {
      {Focus, Chord::exactly(keys::TAB)}};
  CHECK(fired(collect(ring, 0, keys::TAB), Focus));
  CHECK(!fired(collect(ring, Chord::MOD_CTRL, keys::TAB), Focus));

  const std::vector<std::pair<Action, Chord>> none = {
      {Focus, Chord::exactly(keys::TAB)}, {Type, Chord{keys::TAB}}};
  auto plain = collect(none, 0, keys::TAB);
  CHECK(fired(plain, Focus) && !fired(plain, Type));

  const std::vector<std::pair<Action, Chord>> refined = {
      {Home, Chord{keys::LEFT, Chord::MOD_SUPER}},
      {Cycle, Chord::exactly(keys::LEFT, Chord::MOD_SUPER)}};
  auto cmd = collect(refined, Chord::MOD_SUPER, keys::LEFT);
  CHECK(fired(cmd, Cycle) && !fired(cmd, Home));
  auto cmd_opt = collect(refined, Chord::MOD_SUPER | Chord::MOD_ALT, keys::LEFT);
  CHECK(fired(cmd_opt, Home) && !fired(cmd_opt, Cycle));

  const std::vector<std::pair<Action, Chord>> two_exact = {
      {Focus, Chord::exactly(keys::TAB, Chord::MOD_CTRL)},
      {NextTab, Chord::exactly(keys::TAB, Chord::MOD_CTRL)}};
  auto both_exact = collect(two_exact, Chord::MOD_CTRL, keys::TAB);
  CHECK(fired(both_exact, Focus) && fired(both_exact, NextTab));

  const std::vector<std::pair<Action, Chord>> specificity = {
      {Type, Chord{keys::Z}},
      {Undo, Chord{keys::Z, Chord::MOD_CTRL}},
      {Redo, Chord{keys::Z,
                   static_cast<uint8_t>(Chord::MOD_CTRL | Chord::MOD_SHIFT)}}};
  auto redo = collect(specificity, Chord::MOD_CTRL | Chord::MOD_SHIFT, keys::Z);
  CHECK(fired(redo, Redo) && !fired(redo, Undo) && !fired(redo, Type));
  auto undo = collect(specificity, Chord::MOD_CTRL, keys::Z);
  CHECK(fired(undo, Undo) && !fired(undo, Type));
  std::vector<input::ActionDone> by_hand = {
      input::ActionDone(input::DeviceMedium::Keyboard, 0, Undo, 1.f, 0.f,
                        keys::Z, Chord::MOD_CTRL, true),
      input::ActionDone(input::DeviceMedium::Keyboard, 0, Type, 1.f, 0.f,
                        keys::Z, 0, false)};
  input::suppress_permissive_duplicates(by_hand);
  CHECK(fired(by_hand, Undo) && !fired(by_hand, Type));
}

void test_binding_held() {
  for (int current = 0; current < 16; current++) {
    const auto mods = static_cast<uint8_t>(current);
    key_down.fill(false);
    key_down[keys::TAB] = true;
    for (int key : down_for(mods)) key_down[key] = true;
    CHECK(layered_input_detail::binding_held(input::AnyInput{Chord{keys::TAB}}, 0,
                                     mods));
    CHECK(layered_input_detail::binding_held(
              input::AnyInput{Chord{keys::TAB, Chord::MOD_CTRL}}, 0, mods) ==
          ((mods & Chord::MOD_CTRL) == Chord::MOD_CTRL));
    CHECK(layered_input_detail::binding_held(
              input::AnyInput{Chord::exactly(keys::TAB)}, 0, mods) ==
          (mods == 0));
    CHECK(layered_input_detail::binding_held(
              input::AnyInput{Chord::exactly(keys::TAB, Chord::MOD_CTRL)}, 0,
              mods) == (mods == Chord::MOD_CTRL));
  }
  key_down.fill(false);
}

enum class Layer { Main, Other };
struct Rig {
  input::InputCollector collector;
  input::ProvidesMaxGamepadID gamepads;
  ProvidesLayeredInputMapping<Layer> mapper;
  LayeredInputSystem<Layer> system;
  Entity entity;

  explicit Rig(std::map<Layer, std::map<int, input::ValidInputs>> layers)
      : mapper(layers, Layer::Main) {}
  void frame() {
    system.for_each_with(entity, collector, gamepads, mapper, 1.f / 60.f);
    key_pressed.fill(false);
  }
  bool held(Action a) const { return fired(collector.inputs, a); }
  bool pressed(Action a) const { return fired(collector.inputs_pressed, a); }
};

static void press(int key) { key_down[key] = key_pressed[key] = true; }

void test_layered_collection() {
  key_down.fill(false);
  key_pressed.fill(false);
  Rig rig({{Layer::Main,
            {{Focus, {input::AnyInput{Chord::exactly(keys::TAB)},
                      input::AnyInput{Chord::exactly(keys::TAB, Chord::MOD_SHIFT)}}},
             {NextTab, {input::AnyInput{Chord::exactly(keys::TAB, Chord::MOD_CTRL)}}},
             {Home, {input::AnyInput{Chord{keys::LEFT, Chord::MOD_SUPER}}}}}}});

  press(keys::TAB);
  rig.frame();
  CHECK(rig.held(Focus) && rig.pressed(Focus));
  CHECK(!rig.held(NextTab));
  key_down[keys::LEFT_CONTROL] = true;
  rig.frame();
  CHECK(!rig.held(Focus));
  CHECK(rig.held(NextTab) && !rig.pressed(NextTab));
  key_down.fill(false);
  rig.frame();
  CHECK(!rig.held(Focus) && !rig.held(NextTab));

  key_down[keys::LEFT_SHIFT] = true;
  press(keys::TAB);
  rig.frame();
  CHECK(rig.held(Focus) && rig.pressed(Focus));
  key_down.fill(false);
  rig.frame();
  key_down[keys::LEFT_SHIFT] = key_down[keys::LEFT_CONTROL] = true;
  press(keys::TAB);
  rig.frame();
  CHECK(!rig.held(Focus) && !rig.held(NextTab));
  key_down.fill(false);
  rig.frame();

  key_down[keys::LEFT_SUPER] = key_down[keys::LEFT_ALT] = true;
  press(keys::LEFT);
  rig.frame();
  CHECK(rig.held(Home) && rig.pressed(Home));
  key_down.fill(false);
}

void test_overlay_still_borrows_the_whole_key() {
  key_down.fill(false);
  key_pressed.fill(false);
  Rig rig({{Layer::Main,
            {{Focus, {input::AnyInput{Chord::exactly(keys::TAB)}}}}},
           {Layer::Other,
            {{NextTab, {input::AnyInput{Chord{keys::TAB, Chord::MOD_CTRL}}}}}}});
  CHECK(rig.mapper.open_overlay(Layer::Other));
  press(keys::TAB);
  rig.frame();
  CHECK(!rig.held(Focus));
  key_down.fill(false);
}

void test_codec_round_trip() {
  using namespace input_binding_codec;
  const input::ValidInputs originals{
      input::KeyChord{keys::TAB},
      input::KeyChord{keys::TAB, 0},
      input::KeyChord{keys::LEFT, Chord::MOD_SUPER},
      Chord::exactly(keys::TAB),
      Chord::exactly(keys::TAB, Chord::MOD_CTRL),
      Chord::exactly(keys::ENTER, 15)};
  const auto records = encode_bindings(originals);
  CHECK(records[0] == "v1:key:258:0:0");
  CHECK(records[1] == "v1:key:258:0:1");
  CHECK(records[2] == "v1:key:263:8:1");
  CHECK(records[3] == "v1:key:258:0:1:exact");
  CHECK(records[4] == "v1:key:258:2:1:exact");
  const auto decoded = decode_bindings(records);
  CHECK(decoded.has_value());
  if (decoded) {
    CHECK(*decoded == originals);
    CHECK(encode_bindings(*decoded) == records);
    const auto none = std::get<Chord>((*decoded)[3]);
    CHECK(matches(none, 0) && !matches(none, Chord::MOD_CTRL));
  }
  for (const char *bad : {"v1:key:258:0:1:EXACT", "v1:key:258:0:0:exact",
                          "v1:key:258:0:1:exact:x", "v1:key:258:0:1:",
                          "v1:key:258:16:1:exact", "v1:mouse_axis:X:1:exact"})
    CHECK(!decode(bad).has_value());
}

int main() {
  printf("=== exact key chords (#608) ===\n\n");
  struct T {
    const char *n;
    void (*f)();
  };
  T tests[] = {
      {"the_whole_truth_table", test_the_whole_truth_table},
      {"exactly_reads_as_explicit", test_exactly_reads_as_explicit},
      {"acceptance_and_suppression", test_acceptance_and_suppression},
      {"binding_held", test_binding_held},
      {"layered_collection", test_layered_collection},
      {"overlay_still_borrows_the_whole_key",
       test_overlay_still_borrows_the_whole_key},
      {"codec_round_trip", test_codec_round_trip},
  };
  for (auto &t : tests) {
    printf("  %s\n", t.n);
    t.f();
  }
  printf("\n%d/%d checks passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
