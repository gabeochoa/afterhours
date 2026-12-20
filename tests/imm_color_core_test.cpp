// Colour swatches over UIContextCore, on a game's own action enum.
//
// Separate from imm_core_test because the hex field is a text_input and
// text_input includes graphics.h, which the none backend has no API for.
// That is also why the panels take the hex field as a function pointer:
// the arrows and the popover dismissal go through the action port, and
// text editing keeps resolving its own names in the typed path.
//
// Compiled as itself here and again against the static library by
// tests/compiled_ui_check.py.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/color_swatch.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

// Sparse, out of order, and with the text names a hex field needs.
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
  TextBackspace = 37,
  TextCopy = 41,
  TextCut = 43,
  TextDelete = 47,
  TextDeleteWordBack = 53,
  TextDeleteWordForward = 59,
  TextDeleteLineBack = 61,
  TextDeleteLineForward = 67,
  TextEnd = 71,
  TextHome = 73,
  TextPaste = 79,
  TextRedo = 83,
  TextSelectAll = 89,
  TextSelectLeft = 97,
  TextSelectRight = 101,
  TextUndo = 103,
  TextWordLeft = 107,
  TextWordRight = 109,
};

UIContext<GameAction> screen_context() {
  UIContext<GameAction> ctx;
  ctx.screen_width = 800;
  ctx.screen_height = 600;
  return ctx;
}

ComponentConfig swatch_cfg(const std::string &name) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(180), pixels(28)})
      .with_debug_name(name);
}

size_t action_index(GameAction action) {
  return magic_enum::enum_index<GameAction>(action).value();
}

bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

} // namespace

TEST(editor_arrows_are_spent_only_while_the_square_holds_focus) {
  ImmTestHarness h;
  auto ctx = screen_context();
  Color value{60, 101, 156, 255};
  const Color opening = value;
  bool open = true;
  auto emit = [&] {
    return color_swatch_editor(ctx, mk(h.root(), 0), value, open,
                               swatch_cfg("accent_editor"));
  };
  h.begin_frame();
  auto result = emit();
  h.layout_only();
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(open);
  CHECK(h.find("color_sv_square") != nullptr);
  CHECK(h.find("color_hex_field") != nullptr);

  auto &state = result.ent().get<HasColorSwatchState>();
  CHECK(state.editor_square_id >= 0);

  // Focus inside the panel but not on the square: the arrows are not the
  // editor's, and asking would take them from whatever is focused.
  const UIComponent *panel = h.find("color_editor_popover");
  CHECK(panel != nullptr);
  ctx.set_focus(panel->id);
  ctx.last_action = GameAction::WidgetUp;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(same(value, opening));
  CHECK(ctx.last_action == GameAction::WidgetUp);

  // On the square, one press is one step up in value.
  ctx.set_focus(state.editor_square_id);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(ctx.last_action == GameAction::None);
  colors::HSV expected = colors::to_hsv(opening);
  expected.v = std::clamp(expected.v + 0.01f, 0.f, 1.f);
  CHECK(same(value, colors::from_hsv(expected, 255)));

  // Both repeats held cancel out, and neither is left behind for tabbing.
  const Color stepped = value;
  ctx.all_actions_repeat[action_index(GameAction::WidgetUp)] = true;
  ctx.all_actions_repeat[action_index(GameAction::WidgetDown)] = true;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(same(value, stepped));
  CHECK(!ctx.all_actions_repeat[action_index(GameAction::WidgetUp)]);
  CHECK(!ctx.all_actions_repeat[action_index(GameAction::WidgetDown)]);

  // MenuBack dismisses through the popover, once.
  ctx.last_action = GameAction::MenuBack;
  h.begin_frame();
  emit();
  CHECK(!open);
  CHECK(ctx.last_action == GameAction::None);
}

TEST(presets_inline_and_channels_on_a_custom_enum) {
  ImmTestHarness h;
  auto ctx = screen_context();
  Color value{60, 101, 156, 255};
  bool presets_open = true;
  bool inline_open = true;
  h.begin_frame();
  color_swatch_button(ctx, mk(h.root(), 0), value, swatch_cfg("button"));
  color_preset_grid(ctx, mk(h.root(), 1), value, default_color_presets(),
                    swatch_cfg("grid"));
  color_channel_rows(ctx, mk(h.root(), 2), value, swatch_cfg("channels"));
  color_swatch_inline(ctx, mk(h.root(), 3), value, inline_open,
                      swatch_cfg("inline"));
  color_swatch_presets(ctx, mk(h.root(), 4), value, presets_open,
                       default_color_presets(), swatch_cfg("presets"));
  h.coll.merge_entity_arrays();
  CHECK(same(value, Color{60, 101, 156, 255}));
  CHECK(inline_open);
  CHECK(h.find("color_hex_field") != nullptr);
  CHECK(h.find("color_preset_panel") != nullptr);
}

int main() { return ui_test::run_registered_tests("imm colour core tests"); }
