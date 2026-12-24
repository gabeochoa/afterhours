// Break-ross's shop; AFTERHOURS_TEST_FRAMES=N runs it headless for `make test`.

#include <cstdio>
#include <cstdlib>

#include "../../../../ah.h"
#include "../../../../src/graphics.h"
#define AFTER_HOURS_IMM_UI
#include "../../../../src/plugins/ui.h"

#include "shop_scene.h"

using namespace afterhours;
using namespace afterhours::ui;

struct Shop : System<DefaultUIContext> {
  int frames = 0;
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ++frames;
    nested_shop_layout::build_shop(ctx, entity);
  }
};

int main(int, char **) {
  if (const char *env = std::getenv("AFTERHOURS_TEST_FRAMES")) {
    const int test_frames = std::atoi(env);
    graphics::Config config;
    config.display = graphics::DisplayMode::Headless;
    config.width = 1280;
    config.height = 720;
    if (!graphics::init(config))
      return 1;
    SystemManager systems;
    auto shop = std::make_unique<Shop>();
    Shop &screen = *shop;
    ui::setup_with_resolution<>(systems, {config.width, config.height},
                                std::move(shop));
    for (int i = 0; i < test_frames; ++i)
      systems.run(1.f / 60.f);
    graphics::shutdown();
    printf("nested_shop_layout ran %d/%d headless frames\n", screen.frames,
           test_frames);
    return test_frames > 0 && screen.frames == test_frames ? 0 : 1;
  }
  return ui::run<>({.width = 1280, .height = 720, .title = "nested shop layout"},
                   std::make_unique<Shop>());
}
