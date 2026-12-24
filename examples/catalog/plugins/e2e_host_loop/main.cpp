// Whole app + own .e2e: plain=window, --headless --test-script
// counter.e2e drives UI and exits nonzero on failure. See HOST LOOP.

#include <format>
#include <memory>
#include <string>

// Before any afterhours header, or injection compiles out.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#define AFTER_HOURS_IMM_UI

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/app.h>
#include <afterhours/src/plugins/e2e_testing/ui_commands.h>
#include <afterhours/src/plugins/ui.h>

using namespace afterhours;
using namespace afterhours::testing;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 400;

struct Counter : System<DefaultUIContext> {
  int frames = 0;
  int count = 0;
  bool double_taps = false;

  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    const bool loaded = ++frames >= 10;
    auto column = vstack(
        ctx, mk(entity),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(320), pixels(240)})
            .with_absolute_position(40, 40)
            .with_gap(pixels(12))
            .with_debug_name("counter"));

    div(ctx, mk(column.ent(), 0),
        ComponentConfig{}
            .with_label(loaded ? std::format("Count {}", count)
                               : std::string{"Loading..."})
            .with_size(ComponentSize{pixels(240), pixels(40)})
            .with_debug_name("count"));
    if (!loaded)
      return;

    if (button(ctx, mk(column.ent(), 1),
               ComponentConfig{}
                   .with_label("Add")
                   .with_size(ComponentSize{pixels(160), pixels(44)})
                   .with_debug_name("add")))
      count += double_taps ? 2 : 1;

    checkbox(ctx, mk(column.ent(), 2), double_taps,
             ComponentConfig{}
                 .with_label("Double taps")
                 .with_size(ComponentSize{pixels(260), pixels(44)})
                 .with_debug_name("double_taps"));
  }
};

} // namespace

int main(int argc, char *argv[]) {
  SystemManager systems;

  graphics::RunConfig config;
  config.width = kWidth;
  config.height = kHeight;
  config.title = "e2e host loop";
  config.init = [&] {
    set_default_font(load_font_from_file(AFTERHOURS_EXAMPLE_FONT));
    input::add_singleton_components(EntityHelper::createEntity(),
                                    ui::default_keymap<DefaultAction>());
    input::register_update_systems(systems);
    // Real resolution; without it % coords fall back 1280x720.
    ui::setup_with_resolution<>(
        systems, window_manager::Resolution{kWidth, kHeight},
        std::make_unique<Counter>());
    ui::register_render_systems<DefaultAction>(systems);
  };
  config.frame = [&] {
    graphics::begin_frame();
    graphics::clear_background(imm::ThemeDefaults::get().theme.background);
    systems.run(config.fixed_dt > 0.f ? config.fixed_dt
                                      : graphics::get_frame_time());
    graphics::end_frame();
  };

  // Nullptr without script (config untouched). With one: fixed step,
  // runner before frame, per-frame input reset inside.
  auto test = E2EApp::attach(config, argc, argv, [](SystemManager &handlers) {
    ui_commands::register_ui_commands<DefaultAction>(handlers);
  });
  if (test)
    // Without source screenshot writes nothing.
    test->screenshot_source = [] { return &graphics::get_render_texture(); };

  graphics::run(config);

  return test ? test->exit_code : 0;
}
