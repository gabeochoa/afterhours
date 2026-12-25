#include <cstdio>

#include "screens.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui.h>

int main() {
  std::printf("level %d\n", game::saved_level());
  // Blocking loop: the Asyncify case.
  return afterhours::ui::run<>({.title = "web fixture"},
                               game::make_hud(), game::make_settings(),
                               game::make_menu());
}
