#pragma once

#include <memory>

#include <afterhours/ah.h>

namespace game {

struct ScreenState {
  int frames = 0;
  afterhours::EntityID last_button = -1;
};

std::unique_ptr<afterhours::SystemBase> make_hud();
ScreenState &hud_state();
std::unique_ptr<afterhours::SystemBase> make_settings();
ScreenState &settings_state();
std::unique_ptr<afterhours::SystemBase> make_menu();
ScreenState &menu_state();
std::unique_ptr<afterhours::SystemBase> make_inventory();
ScreenState &inventory_state();
std::unique_ptr<afterhours::SystemBase> make_map();
ScreenState &map_state();
std::unique_ptr<afterhours::SystemBase> make_dialogue();
ScreenState &dialogue_state();

float run_sim();
int run_combat();
const char *plain_text();

} // namespace game
