// nested_shop_layout — an absolute shop panel whose contents are ordinary
// flow: a title, an expanding column of percent-width buttons, and a footer
// sized by its children. This is break-ross's shop, the tree that originally
// fell apart; shop_scene.h explains each sizing choice where it's made, and
// tests/nested_shop_layout_test.cpp pins the solved rects at two resolutions.
//
// Resize the window and the panel keeps its proportions while the buttons
// stay inside it, because no size in the tree is measured against anything
// but its parent or the reference resolution.
//
// With AFTERHOURS_TEST_FRAMES=N set, the same UI runs headless for N frames
// and exits 0 only if the shop was built every frame (used by `make test`).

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
