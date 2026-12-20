#pragma once

// The catalog hello, headless, for the lite flag binaries.
//
// This is examples/catalog/ui/hello with its test-frames path taken
// unconditionally, because that main opens a window when the environment
// does not say otherwise and a CI binary must not. Each binary that
// includes this static-asserts its own flags first.

#ifndef AFTER_HOURS_LITE_RUNTIME
#define FMT_HEADER_ONLY
#endif
#include <cstdio>

#include <afterhours/ah.h>
#include <afterhours/src/exception_policy.h>
#include <afterhours/src/type_token.h>
#include <afterhours/src/graphics.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>

namespace lite_hello {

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

inline int run(const char *label) {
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
  printf("%s hello ran %d/3 headless frames\n", label, screen.frames);
  return screen.frames == 3 ? 0 : 1;
}

} // namespace lite_hello
