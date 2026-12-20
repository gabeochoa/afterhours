#include <cstdio>

#include "screens.h"

#include <afterhours/src/plugins/ui.h>

int main() {
  using namespace afterhours;

  const float sim = game::run_sim();
  const int combat = game::run_combat();

  SystemManager systems;
  ui::setup_with_resolution<>(
      systems, window_manager::Resolution{1280, 1080}, game::make_hud(),
      game::make_settings(), game::make_menu(), game::make_inventory(),
      game::make_map(), game::make_dialogue());
  for (int frame = 0; frame < 2; frame++)
    systems.run(1.f / 60.f);

  int failures = 0;
  const auto report = [&](const char *name, const game::ScreenState &state) {
    const auto rect = ui::UICollectionHolder::getEntityForIDEnforce(
                          state.last_button)
                          .get<ui::UIComponent>()
                          .rect();
    std::printf("%s frames=%d last=%.0fx%.0f at %.0f,%.0f\n", name,
                state.frames, rect.width, rect.height, rect.x, rect.y);
    if (state.frames != 2 || rect.width <= 0.f || rect.height <= 0.f)
      failures++;
  };
  report("hud", game::hud_state());
  report("settings", game::settings_state());
  report("menu", game::menu_state());
  report("inventory", game::inventory_state());
  report("map", game::map_state());
  report("dialogue", game::dialogue_state());
  std::printf("sim=%.2f combat=%d text=%s\n", sim, combat,
              game::plain_text());
  if (sim < 9.9f || sim > 10.1f || combat != 7)
    failures++;
  return failures == 0 ? 0 : 1;
}
