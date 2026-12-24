// An injected arrow and click, all the way through InputSystem, the default
// keymap and BeginUIContextManager into a submenu. menu_test stages keys the
// way Begin samples them, which is faster and covers the behaviour, but it
// leaves this link unproven -- and a key the library never receives would
// look exactly like a menu that ignored it.

#ifndef AFTER_HOURS_ENABLE_E2E_TESTING
#define AFTER_HOURS_ENABLE_E2E_TESTING
#endif

#include "menu_driver.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/ui/utilities.h>

#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using menu_test_driver::MenuDriver;

namespace {
std::vector<MenuItem> nested_sample() {
  return {
      MenuItem{"Open", "Cmd+O", false, false},
      MenuItem::submenu(
          "Export",
          {MenuItem{"PDF", "", false, false},
           MenuItem::check("Word document", true, "Cmd+E"),
           MenuItem::submenu("More formats",
                             {MenuItem{"Plain text", "", false, false},
                              MenuItem{"HTML", "", false, false}}),
           MenuItem{"Print", "Cmd+P", false, false}}),
      MenuItem{"Quit", "Cmd+Q", false, false},
  };
}
} // namespace

TEST(submenu_through_the_real_input_injector) {
  namespace test_input = testing::test_input;
  if (!EntityHelper::has_singleton<input::InputCollector>())
    input::add_singleton_components(
        EntityHelper::createPermanentEntity(),
        ui::default_keymap<ui_test::TestInputAction>());
  Entity &input_entity = EntityHelper::get_singleton<input::InputCollector>();
  test_input::detail::test_mode = true;
  test_input::reset_all();

  MenuDriver d(nested_sample());
  d.sample_input = [&](MenuDriver &driver) {
    test_input::reset_frame();
    input::InputSystem input_system;
    input_system.for_each_with(
        input_entity, input_entity.get<input::InputCollector>(),
        input_entity.get<input::ProvidesMaxGamepadID>(),
        input_entity.get<input::ProvidesInputMapping>(), driver.dt);
    BeginUIContextManager<ui_test::TestInputAction> begin;
    begin.for_each_with(driver.h.context_entity(), driver.ctx(), driver.dt);
  };
  test_input::set_mouse_position(-10.f, -10.f);
  d.frame();

  test_input::simulate_arrow_down();
  d.frame(); // Export
  test_input::simulate_arrow_right();
  d.frame();
  CHECK(d.levels() == 2);
  test_input::simulate_arrow_down();
  d.frame();
  test_input::simulate_arrow_down();
  d.frame(); // More formats
  test_input::simulate_arrow_right();
  d.frame();
  CHECK(d.levels() == 3);

  // And an injected click on a nested leaf, through the mouse edges.
  const RectangleType html = d.rect("menu_submenu_2_item_1");
  test_input::simulate_click(html.x + html.width * 0.5f,
                             html.y + html.height * 0.5f);
  d.frame();
  const MenuSelection chosen = d.frame();
  CHECK(chosen.path == std::vector<int>({1, 2, 1}));
  CHECK(!d.open);

  test_input::detail::test_mode = false;
  test_input::reset_all();
}

int main() {
  // Raylib, because the none backend's input stubs ignore the injector
  // outright and would log a notimplemented line per binding per frame.
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("menu submenu injector");
  graphics::shutdown();
  return result;
}
