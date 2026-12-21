// e2e_host_loop -- a whole app that also runs its own .e2e script.
//
// Run it plainly and you get the window. Run it with `--headless
// --test-script counter.e2e`, which is what `make test` does, and the same
// binary drives its own UI with synthetic clicks, checks what landed, and
// exits non-zero when an assertion fails. There is no second test binary and
// no test-only copy of the screen, because a script is only worth trusting
// when it's exercising the app people actually run.
//
// The library shipped the engine for a long time without writing this wiring
// down once, so every consumer reverse-engineered it from five headers. Most
// of it now lives in E2EApp, and what's left is the handful of decisions
// below. The HOST LOOP section in e2e_testing.h explains each one.

#include <format>
#include <memory>
#include <string>

// The switch, and it has to come before any afterhours header. Without it the
// input system compiles its injection branches out, so every synthetic click
// goes to the real platform instead and the script clicks nothing at all.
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

// The app itself. Three widgets, plus one deliberate inconvenience: the data
// "loads" ten frames in, the way real data arrives after the window does. A
// script that clicks on frame one clicks empty space, so counter.e2e has to
// settle before it starts, and that line is the point rather than boilerplate.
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
    // Sokol has no face of its own, so an app gives it one before the UI
    // copies the default font into its FontManager. A real app ships its own
    // font; this one borrows the library's bundled Roboto, whose path the
    // makefile passes in.
    set_default_font(load_font_from_file(AFTERHOURS_EXAMPLE_FONT));
    input::add_singleton_components(EntityHelper::createEntity(),
                                    ui::default_keymap<DefaultAction>());
    input::register_update_systems(systems);
    // This registers the resolution singleton at the size the app really
    // runs at. Percentage coordinates in a script resolve against it, and
    // without it they quietly fall back to 1280x720.
    ui::setup_with_resolution<>(
        systems, window_manager::Resolution{kWidth, kHeight},
        std::make_unique<Counter>());
    ui::register_render_systems<DefaultAction>(systems);
  };
  config.frame = [&] {
    graphics::begin_frame();
    graphics::clear_background(imm::ThemeDefaults::get().theme.background);
    // attach() pins a fixed step for a scripted run, so the app and the
    // runner stay in lockstep. A windowed run has no fixed step and uses the
    // real frame time.
    systems.run(config.fixed_dt > 0.f ? config.fixed_dt
                                      : graphics::get_frame_time());
    graphics::end_frame();
  };

  // The whole host loop. Without --e2e or --test-script this returns nullptr
  // and leaves config exactly as it found it, which is why it's safe to ship
  // in the app. With a script, it takes over the display mode and the fixed
  // step, then ticks the runner ahead of config.frame every frame, so a click
  // the script injects is read by the input system in that same frame. The
  // per-frame test_input::reset_frame() lives inside that tick, so a
  // synthetic press can't stay pressed and swallow the script's next click.
  //
  // The callback registers the command packs this app wants on top of the
  // built-ins. UI commands are the one almost everyone needs, since click_ui
  // and assert_ui come from there, and they're separate because an app
  // without the UI plugin shouldn't have to include it.
  auto test = E2EApp::attach(config, argc, argv, [](SystemManager &handlers) {
    ui_commands::register_ui_commands<DefaultAction>(handlers);
  });
  if (test)
    // Where `screenshot <name>` gets its pixels. Leave this out and the
    // command queues its name and writes nothing, which looks exactly like a
    // capture that worked until someone goes looking for the file.
    test->screenshot_source = [] { return &graphics::get_render_texture(); };

  graphics::run(config);

  // On a headless run, cleanup has already printed the runner's results and
  // recorded the exit code, so a failed assertion fails the process. A script
  // that only prints its failures is a script CI will happily pass forever.
  return test ? test->exit_code : 0;
}
