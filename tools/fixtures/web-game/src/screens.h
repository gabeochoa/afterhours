#pragma once

#include <memory>

#include <afterhours/ah.h>

namespace game {

std::unique_ptr<afterhours::SystemBase> make_hud();
std::unique_ptr<afterhours::SystemBase> make_settings();
std::unique_ptr<afterhours::SystemBase> make_menu();
int saved_level();

} // namespace game
