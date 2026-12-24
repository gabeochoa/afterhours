// Hello headless -fno-exceptions; keeps theme_io blocker gone.

#define FMT_HEADER_ONLY
#include <cstdio>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>

static_assert(AFTER_HOURS_EXCEPTIONS == 0,
              "no_exceptions_hello_test must be built with "
              "-fno-exceptions; see tests/Makefile");

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Hello : System<DefaultUIContext> {
  int frames = 0;
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ++frames;
    if (button(ctx, mk(entity), "Hello World!"))
      printf("clicked\n");
  }
};

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  if (!graphics::init(config))
    return 1;
  SystemManager systems;
  auto hello = std::make_unique<Hello>();
  Hello &screen = *hello;
  ui::setup_with_resolution<>(systems, {config.width, config.height},
                              std::move(hello));
  for (int i = 0; i < 3; ++i)
    systems.run(1.f / 60.f);
  graphics::shutdown();
  printf("no-exceptions hello ran %d/3 headless frames\n", screen.frames);
  return screen.frames == 3 ? 0 : 1;
}
