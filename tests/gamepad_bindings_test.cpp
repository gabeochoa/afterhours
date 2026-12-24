// One source, three targets (none, raylib, sokol). That is the whole point
// of the test, so nothing here is behind a backend macro except the raylib
// enums themselves: a game should not need one spelling per backend, and
// before this it cast every entry because raylib's button and axis were its
// own enums while the others were a struct and an int.
#define FMT_HEADER_ONLY
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_SOKOL) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_NONE 1
#endif
#include <afterhours/src/plugins/input_binding_codec.h>
#include <afterhours/src/plugins/input_prompts.h>
#include <afterhours/src/plugins/input_system.h>

#include <array>
#include <cstdio>
#include <map>
#include <string>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

enum struct Action { Drop, Left, Right, Pause };

// tetr's get_mapping shape, with the casts taken out and nothing else
// changed. The bare button is the case that used to fail quietly: as an int
// it compiled on none and sokol by becoming a key chord.
static std::map<Action, input::ValidInputs> get_mapping() {
  return {
      {Action::Drop,
       {keys::SPACE, gamepad_buttons::RIGHT_FACE_DOWN,
        gamepad_buttons::LEFT_FACE_DOWN}},
      {Action::Left,
       {keys::LEFT, input::GamepadAxisWithDir{gamepad_axes::LEFT_X, -1}}},
      {Action::Right,
       {keys::RIGHT, input::GamepadAxisWithDir{gamepad_axes::LEFT_X, 1}}},
      {Action::Pause,
       {keys::ESCAPE, gamepad_buttons::MIDDLE_RIGHT,
        input::GamepadAxisWithDir{gamepad_axes::RIGHT_TRIGGER, 1}}},
  };
}

static int takes_an_int(int code) { return code; }

int main() {
#if defined(AFTER_HOURS_USE_RAYLIB)
  const char *backend = "raylib";
#elif defined(AFTER_HOURS_SOKOL)
  const char *backend = "sokol";
#else
  const char *backend = "none";
#endif

  const auto mapping = get_mapping();
  check(mapping.size() == 4, "mapping has four actions");

  const auto &drop = mapping.at(Action::Drop);
  check(drop.size() == 3, "drop has three bindings");
  check(std::holds_alternative<input::KeyChord>(drop[0]) &&
            std::get<input::KeyChord>(drop[0]).key == keys::SPACE,
        "a key is still a key chord");
  check(std::holds_alternative<input::GamepadButton>(drop[1]),
        "a bare button constant is a button, not a key chord");
  check(std::get<input::GamepadButton>(drop[1]).value == 7,
        "RIGHT_FACE_DOWN keeps raylib's 7");
  check(std::get<input::GamepadButton>(drop[2]).value == 3,
        "LEFT_FACE_DOWN keeps raylib's 3");

  const auto &left = std::get<input::GamepadAxisWithDir>(
      mapping.at(Action::Left)[1]);
  const auto &right = std::get<input::GamepadAxisWithDir>(
      mapping.at(Action::Right)[1]);
  check(left.axis.value == 0 && left.dir == -1, "left is LEFT_X at -1");
  check(right.axis.value == 0 && right.dir == 1, "right is LEFT_X at +1");
  check(left.axis == right.axis, "the two directions share an axis");
  check(std::holds_alternative<input::GamepadAxisWithDir>(
            mapping.at(Action::Pause)[2]) &&
            std::get<input::GamepadAxisWithDir>(mapping.at(Action::Pause)[2])
                    .axis.value == 5,
        "RIGHT_TRIGGER keeps raylib's 5");

  // Every constant, because a typo in the table is invisible until a pad
  // does the wrong thing.
  const std::array<int, 18> buttons = {
      gamepad_buttons::UNKNOWN,         gamepad_buttons::LEFT_FACE_UP,
      gamepad_buttons::LEFT_FACE_RIGHT, gamepad_buttons::LEFT_FACE_DOWN,
      gamepad_buttons::LEFT_FACE_LEFT,  gamepad_buttons::RIGHT_FACE_UP,
      gamepad_buttons::RIGHT_FACE_RIGHT, gamepad_buttons::RIGHT_FACE_DOWN,
      gamepad_buttons::RIGHT_FACE_LEFT, gamepad_buttons::LEFT_TRIGGER_1,
      gamepad_buttons::LEFT_TRIGGER_2,  gamepad_buttons::RIGHT_TRIGGER_1,
      gamepad_buttons::RIGHT_TRIGGER_2, gamepad_buttons::MIDDLE_LEFT,
      gamepad_buttons::MIDDLE,          gamepad_buttons::MIDDLE_RIGHT,
      gamepad_buttons::LEFT_THUMB,      gamepad_buttons::RIGHT_THUMB};
  const std::array<int, 6> axes = {gamepad_axes::LEFT_X, gamepad_axes::LEFT_Y,
                                   gamepad_axes::RIGHT_X, gamepad_axes::RIGHT_Y,
                                   gamepad_axes::LEFT_TRIGGER,
                                   gamepad_axes::RIGHT_TRIGGER};
  bool sequential = true;
  for (size_t i = 0; i < buttons.size(); ++i)
    sequential = sequential && buttons[i] == static_cast<int>(i);
  for (size_t i = 0; i < axes.size(); ++i)
    sequential = sequential && axes[i] == static_cast<int>(i);
  check(sequential, "18 buttons are 0..17 and 6 axes are 0..5, in order");

  // Runtime codes, where there is no constant to drop in.
  check(input::button(7) == input::GamepadButton(gamepad_buttons::RIGHT_FACE_DOWN),
        "button(7) is the face-down button");
  check(input::button(gamepad_buttons::LEFT_THUMB).value == 16,
        "button(code) takes a constant too");
  check(input::axis(2).value == 2 && input::axis(gamepad_axes::RIGHT_Y).value == 3,
        "axis() takes an int or a constant");
  const input::ValidInputs captured{
      input::button(gamepad_button_from_name("RIGHT_FACE_DOWN")),
      input::axis(gamepad_axis_from_name("LEFT_X"), 1),
      input::axis(gamepad_axes::LEFT_Y, -1)};
  check(std::get<input::GamepadButton>(captured[0]).value == 7,
        "a name from a settings file binds as a button");
  check(std::get<input::GamepadAxisWithDir>(captured[1]).axis.value == 0 &&
            std::get<input::GamepadAxisWithDir>(captured[1]).dir == 1,
        "axis(int, dir) is the whole binding");
  check(std::get<input::GamepadAxisWithDir>(captured[2]).axis.value == 1 &&
            std::get<input::GamepadAxisWithDir>(captured[2]).dir == -1,
        "axis(code, dir) is the whole binding");
  check(gamepad_button_from_name("NOPE") == -1,
        "an unknown name still answers -1");

  // The int spellings games already have.
  constexpr int as_constexpr = gamepad_buttons::RIGHT_FACE_DOWN;
  static_assert(as_constexpr == 7);
  const int as_int = gamepad_axes::LEFT_X;
  std::array<int, 18> press_count{};
  press_count[gamepad_buttons::RIGHT_FACE_DOWN] += 2;
  int switched = 0;
  switch (takes_an_int(gamepad_buttons::MIDDLE_RIGHT)) {
  case gamepad_buttons::MIDDLE_RIGHT:
    switched = 15;
    break;
  default:
    switched = -1;
  }
  check(as_int == 0 && press_count[7] == 2 && switched == 15,
        "constexpr int, array index, int parameter and switch case all hold");
  check(gamepad_buttons::RIGHT_FACE_DOWN == 7 &&
            7 == gamepad_buttons::RIGHT_FACE_DOWN &&
            gamepad_buttons::RIGHT_FACE_DOWN + 1 == 8,
        "comparisons and arithmetic against ints hold");
  check(static_cast<input::GamepadButton>(gamepad_buttons::RIGHT_FACE_DOWN)
                .value == 7 &&
            static_cast<input::GamepadAxis>(gamepad_axes::LEFT_X).value == 0 &&
            static_cast<input::GamepadButton>(7).value == 7 &&
            static_cast<int>(input::button(9)) == 9,
        "the casts games wrote before still compile and mean the same");
  check(input::GamepadButton{3}.value == 3 &&
            input::GamepadAxisWithDir{0, 1}.axis.value == 0,
        "GamepadButton{3} and an int axis keep working");
  check(!(input::button(7) == input::button(8)), "different buttons differ");

  // Consumers that templated around the old duality.
  check(input_binding_codec::encode(drop[1]) == "v1:gamepad_button:RightFaceDown",
        "the codec still names the button");
  check(input_binding_codec::encode(mapping.at(Action::Right)[1]) ==
            "v1:gamepad_axis:LeftX:1",
        "the codec still names the axis");
  const auto decoded = input_binding_codec::decode("v1:gamepad_button:7");
  check(decoded && std::get<input::GamepadButton>(*decoded).value == 7,
        "a legacy numeric save still decodes");
  check(input_prompts::format_binding(drop[1]) == "Face down",
        "the prompt label is unchanged");
  check(input_prompts::format_binding(mapping.at(Action::Left)[1]) ==
            "Left stick X -",
        "the axis prompt label is unchanged");

#ifdef AFTER_HOURS_USE_RAYLIB
  // Raylib's own enums still convert in, so code that named them directly
  // does not have to change. Assigning back out to a raylib::GamepadButton
  // variable is the one spelling that now wants a cast, since the type is
  // no longer that enum.
  const input::GamepadButton from_enum = raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN;
  const input::GamepadAxis axis_from_enum = raylib::GAMEPAD_AXIS_LEFT_X;
  check(from_enum.value == 7 && axis_from_enum.value == 0,
        "raylib's enums convert in");
  check(input::ValidInputs{raylib::GAMEPAD_BUTTON_MIDDLE_RIGHT}.size() == 1 &&
            std::holds_alternative<input::GamepadButton>(
                input::ValidInputs{raylib::GAMEPAD_BUTTON_MIDDLE_RIGHT}[0]),
        "a raylib enum in ValidInputs is a button");
  const input::ValidInputs raylib_spelling{
      raylib::KEY_SPACE, raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN,
      input::GamepadAxisWithDir{raylib::GAMEPAD_AXIS_LEFT_X, 1}};
  check(raylib_spelling.size() == 3 &&
            std::get<input::KeyChord>(raylib_spelling[0]).key == keys::SPACE &&
            std::get<input::GamepadButton>(raylib_spelling[1]).value == 7 &&
            std::get<input::GamepadAxisWithDir>(raylib_spelling[2]).axis.value == 0,
        "a map written in raylib's enums still means what it meant");
  check(input::name_for_button(gamepad_buttons::RIGHT_FACE_DOWN) ==
            "PS3: Cross, Xbox: A",
        "name_for_button takes a bare constant");
  check(static_cast<raylib::GamepadButton>(from_enum.value) ==
            raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN,
        "the cast back to raylib's enum is exact");
#endif

  std::printf("gamepad_bindings (%s): %d/%d checks passed\n", backend,
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
