// The wider UI and graphics closure in the lite runtime profile.
//
// Hello proves ui.h. This is the headers a game reaches for next -- text
// input, colour swatches, charts, menus, modals, validation, the profiler
// with profiling actually on, image and font files -- built headless on
// raylib with both flags off and audited from its dependency file. A game
// action enum with holes in it and half the vocabulary missing is here
// too, because DefaultAction would let a table that only works for the
// library's own enum pass: known names are requires expressions, and the
// count, the bit, and the runtime name come from the table the game
// declared. docs/lite-profile.md has the scope.

#include "lite_runtime_check.h"

// raylib carries stb_image, so the implementation is already on the link line.
#include <afterhours/ah.h>
#include <afterhours/src/exception_policy.h>
#include <afterhours/src/font_catalog.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>
#include <afterhours/src/plugins/modal.h>
#include <afterhours/src/plugins/toast.h>
#include <afterhours/src/plugins/ui.h>
#include <afterhours/src/plugins/ui/color_swatch.h>
#include <afterhours/src/plugins/ui/debug_overlay.h>
#include <afterhours/src/plugins/ui/folded_range.h>
#include <afterhours/src/plugins/ui/form.h>
#include <afterhours/src/plugins/ui/layout_inspector.h>
#include <afterhours/src/plugins/ui/line_chart.h>
#include <afterhours/src/plugins/ui/profiler.h>
#include <afterhours/src/plugins/ui/settings_presets.h>
#include <afterhours/src/plugins/ui/shimmer.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/validation_systems.h>
#include <afterhours/src/plugins/ui_motion.h>
#include <afterhours/src/type_token.h>

#include <memory>
#include <string>
#include <vector>

static_assert(AFTER_HOURS_EXCEPTIONS == 0 && AFTER_HOURS_RTTI == 0,
              "lite_runtime_ui_test must be built with -fno-exceptions "
              "-fno-rtti; see tests/Makefile");
static_assert(AFTERHOURS_ENABLE_PROFILING == 1,
              "the profiler is meant to be on here, so its clock is the "
              "lite one and not a stub");

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

// Sparse, and missing MenuBack, the arrows, and every text action.
enum struct GameAction {
  None,
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  Jump = 9,
};

} // namespace

template <> struct afterhours::enum_table_for<GameAction> {
  static constexpr afterhours::enum_table::Entry<GameAction> values[] = {
      {GameAction::None, "None"},
      {GameAction::WidgetMod, "WidgetMod"},
      {GameAction::WidgetNext, "WidgetNext"},
      {GameAction::WidgetBack, "WidgetBack"},
      {GameAction::WidgetPress, "WidgetPress"},
      {GameAction::Jump, "Jump"},
  };
};

namespace {

void a_games_own_actions() {
  static_assert(requires { GameAction::WidgetNext; });
  static_assert(enum_count<GameAction>() == 6);
  static_assert(enum_index(GameAction::Jump) == 5);
  CHECK(enum_from_name<GameAction>("Jump") == GameAction::Jump);
  CHECK(!enum_from_name<GameAction>("MenuBack").has_value());
  CHECK(enum_contains<GameAction>("WidgetPress"));

  UIContext<GameAction> ctx;
  CHECK(ctx.all_actions.size() == 6);
  ctx.last_action = GameAction::Jump;
  CHECK(ctx.pressed(GameAction::Jump));
  ctx.all_actions[enum_index(GameAction::Jump).value()] = true;
  CHECK(ctx.is_held_down(GameAction::Jump));
  ctx.all_actions_repeat[enum_index(GameAction::WidgetNext).value()] = true;
  CHECK(ctx.pressed_or_repeat(GameAction::WidgetNext));
  // No arrows and no WidgetDown, so tabbing is the two names it has.
  ctx.process_tabbing(ctx.ROOT);
  CHECK(ctx.pressed_forward_navigation() == false);

  const auto mapping = default_keymap<GameAction>();
  CHECK(mapping.contains(static_cast<int>(GameAction::WidgetNext)));
  CHECK(mapping.contains(static_cast<int>(GameAction::WidgetPress)));
  CHECK(!mapping.contains(static_cast<int>(GameAction::Jump)));
  CHECK(mapping.size() == 4);

  // A host enum with no text actions is told so by name, from the table.
  CHECK(!text_input::has_editing_action<GameAction>("TextCopy"));
  CHECK(text_input::has_editing_action<DefaultAction>("TextCopy"));
  CHECK(enum_count<DefaultAction>() == 28);
  CHECK(enum_from_name<DefaultAction>("TextWordRight") ==
        DefaultAction::TextWordRight);

  // The systems that ask for an action by name, instantiated for an enum
  // that does not carry it.
  BeginUIContextManager<GameAction> begin;
  input::ActionDone done;
  done.action = static_cast<int>(GameAction::Jump);
  done.amount_pressed = 1.f;
  const auto bits = begin.inputs_as_bits({done});
  CHECK(bits[enum_index(GameAction::Jump).value()]);
  HandleDragGroupsPostLayout<GameAction> drags;
  CHECK(!drags.cancel_requested(ctx));
}

void library_enum_names() {
  CHECK_TEXT(std::string(Theme::usage_name(Theme::Usage::FontMuted)),
             "FontMuted");
  CHECK_TEXT(std::string(translation::language_name(translation::Language::Arabic)),
             "Arabic");
  CHECK_TEXT(accessible_role_name(AccessibleRole::ProgressBar), "progress_bar");
  AccessibleRole role;
  CHECK(accessible_role_from_name("text_input", role) &&
        role == AccessibleRole::TextInput);
  CHECK(ui_motion::kMotionProperties == 7);
  LayoutInspector<DefaultAction> inspector(DefaultAction::MenuBack);
  CHECK_TEXT(inspector.enum_str(JustifyContent::SpaceBetween), "SpaceBetween");
  CHECK_TEXT(inspector.enum_str(FlexWrap::NoWrap), "NoWrap");
  LayoutDebugOverlay<DefaultAction> overlay(DefaultAction::MenuBack);
  CHECK(!overlay.enabled);
  validation::ValidateMinTouchTarget touch;
  validation::ValidateCornerRadiusScale corners;
  (void)touch;
  (void)corners;
  CHECK_TEXT(input::name_for_button(raylib::GAMEPAD_BUTTON_LEFT_THUMB), "GAMEPAD_BUTTON_LEFT_THUMB");
}

fs::path scratch() {
  std::error_code ec;
  const fs::path dir = fs::temp_directory_path(ec) /
                       format_text("afterhours-lite-ui-{}", steady_now_ns());
  fs::create_directories(dir, ec);
  return dir;
}

void theme_image_and_font_files(const fs::path &dir) {
  Theme theme;
  theme.roundness = 0.1234567f;
  theme.click_activation_mode = ClickActivationMode::Press;
  const std::string text = theme_io::to_string(theme);
  CHECK(text.find("roundness = 0.123457\n") != std::string::npos);
  CHECK(text.find("click_activation_mode = Press\n") != std::string::npos);
  CHECK(text.find("font_muted = #") != std::string::npos);
  const fs::path file = dir / "café.theme";
  CHECK(theme_io::save(theme, file));
  const auto loaded = theme_io::load(file);
  CHECK(loaded && loaded->click_activation_mode == ClickActivationMode::Press);
  CHECK(loaded && loaded->roundness > 0.1234f && loaded->roundness < 0.1235f);
  CHECK(!theme_io::load(dir / "missing.theme").has_value());

  const auto made = make_image(4, 3, Color{10, 20, 30, 255});
  CHECK(made.has_value());
  const fs::path png = dir / "日本-😀.png";
  CHECK(made && export_image(*made, png));
  const auto back = load_image(png);
  CHECK(back && back->width == 4 && back->height == 3);
  CHECK(back && back->pixel(0, 0).r == 10);
  CHECK(!load_image(dir / "missing.png").has_value());
  CHECK(font_catalog::list_fonts_in({dir.string()}).faces.empty());
}

struct Screen : System<DefaultUIContext> {
  int frames = 0;
  float volume = 0.5f;
  bool muted = false;
  std::string title = "café";
  profiling::Snapshot snapshot;

  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    frames++;
    button(ctx, mk(entity, 0), "Play");
    slider(ctx, mk(entity, 1), volume,
           ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(40)}));
    toggle_switch(ctx, mk(entity, 2), muted,
                  ComponentConfig{}.with_label("Muted"));
    imm::text_input(ctx, mk(entity, 3), title,
                    ComponentConfig{}.with_size({pixels(240), pixels(36)}));
    color_swatch_button(ctx, mk(entity, 4), Color{60, 101, 156, 255},
                        ComponentConfig{}
                            .with_size(ComponentSize{pixels(180), pixels(28)})
                            .with_debug_name("accent"));
    ChartSeries series{"frames", {{0, 0}, {1, 100}, {2, 25}},
                       Color{10, 20, 30, 255}};
    line_chart(ctx, mk(entity, 5), {series}, LineChartOptions{},
               ComponentConfig{}
                   .with_size({pixels(480), pixels(220)})
                   .with_debug_name("chart"));
    profiler_view(ctx, mk(entity, 6), snapshot);
  }
};

int a_real_screen() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  if (!graphics::init(config))
    return 1;
  profiling::Collector collector;
  CHECK(collector.start());
  SystemManager systems;
  auto screen = std::make_unique<Screen>();
  Screen &shown = *screen;
  ui::setup_with_resolution<>(systems, {config.width, config.height},
                              std::move(screen));
  for (int i = 0; i < 3; i++) {
    systems.run(1.f / 60.f);
    collector.end_frame();
    shown.snapshot = collector.snapshot();
  }
  graphics::shutdown();
  CHECK(shown.frames == 3);
  CHECK(shown.snapshot.frames == 3);
  CHECK(profiling::snapshot_to_collapsed(shown.snapshot).find("frame;") !=
        std::string::npos);
  return 0;
}

} // namespace

int main() {
  a_games_own_actions();
  library_enum_names();
  const fs::path dir = scratch();
  theme_image_and_font_files(dir);
  const int screen = a_real_screen();
  std::error_code ec;
  fs::remove_all(dir, ec);
  const int checks = lite_test::finish("lite_runtime_ui_test");
  return screen ? screen : checks;
}
