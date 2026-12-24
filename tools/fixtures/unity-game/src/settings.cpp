#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace settings_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Settings : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ScreenState &state = settings_state();
    state.frames++;
    auto column = div(ctx, mk(entity, 1),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(340), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("settings"));
    int i = 0;
    for (const char *label : {"Volume", "Brightness", "Controls", "Back"})
      state.last_button = button(ctx, mk(column.ent(), i++),
          ComponentConfig{}.with_label(label)
              .with_size(ComponentSize{pixels(340), pixels(36)})).ent().id;
  }
};

} // namespace settings_screen

ScreenState &settings_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_settings() {
  return std::make_unique<settings_screen::Settings>();
}

} // namespace game
