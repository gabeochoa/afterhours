// Mouse position, chords, bindings, UI context, and a pointer sample,
// with no input backend in the TU. The frame system samples the real
// pointer and the modifiers that came with an action; a screen file only
// reads the values.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/plugins/input_binding_codec.h>
#include <afterhours/src/plugins/input_types.h>
#include <afterhours/src/plugins/ui/context.h>
#include <afterhours/src/plugins/ui/imm_components.h>

#include <cstdio>
#include <variant>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

int main() {
  using namespace input_types;

  const KeyChord chord{keys::ENTER, KeyChord::MOD_CTRL};
  CHECK(chord.has_explicit_modifiers);
  CHECK(modifiers_from([](int key) {
          return key == keys::LEFT_CONTROL || key == keys::RIGHT_SHIFT;
        }) == (KeyChord::MOD_CTRL | KeyChord::MOD_SHIFT));

  const ValidInputs bindings{
      chord, GamepadAxisWithDir{gamepad_axes::LEFT_X, -1},
      MouseAxisWithDir{MouseAxis::Y, 1},
      static_cast<GamepadButton>(gamepad_buttons::RIGHT_FACE_DOWN)};
  const auto decoded =
      input_binding_codec::decode_bindings(
          input_binding_codec::encode_bindings(bindings));
  CHECK(decoded && decoded->size() == bindings.size());
  CHECK(decoded && std::get<KeyChord>((*decoded)[0]) == chord);
  CHECK(MAX_GAMEPAD_ID == 8 && MAX_MOUSE_BUTTONS == 8);
  CHECK(WheelDeltaKind::Precise != WheelDeltaKind::Notched);

  const ActionDone done{DeviceMedium::Keyboard, 0, 3, 1.f, 0.f, keys::ENTER,
                        KeyChord::MOD_CTRL, true};
  CHECK(done.matched_key == keys::ENTER);

  ui::UIContext<ui::DefaultAction> context;
  context.mouse.update(0.016f, 7, PointerSample{{100.f, 50.f}, true});
  CHECK(context.mouse.just_pressed);
  CHECK(context.mouse.pos.x == 100.f);
  context.mouse.update(0.016f, 7, PointerSample{{104.f, 50.f}, false});
  CHECK(context.mouse.just_released);
  CHECK(context.mouse.delta.x == 4.f);
  CHECK(context.mouse.click_count == 1);

  // Exact means the modifiers held when the action arrived, not whatever
  // a backend would say whenever a widget asks.
  context.last_action = ui::DefaultAction::WidgetPress;
  context.last_action_modifiers = KeyChord::MOD_CTRL;
  context.modifiers_at_last_action = KeyChord::MOD_CTRL | KeyChord::MOD_SHIFT;
  CHECK(!context.pressed_exact(ui::DefaultAction::WidgetPress));
  CHECK(context.last_action == ui::DefaultAction::WidgetPress);
  context.modifiers_at_last_action = KeyChord::MOD_CTRL;
  CHECK(context.pressed_exact(ui::DefaultAction::WidgetPress));
  CHECK(context.last_action == ui::DefaultAction::None);

  std::printf("input_types_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}
