#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace settings_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Settings : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto column = div(ctx, mk(entity, 1),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(340), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("settings"));
    button(ctx, mk(column.ent(), 0),
           ComponentConfig{}
               .with_label("Volume")
               .with_size(ComponentSize{pixels(340), pixels(36)}));
    button(ctx, mk(column.ent(), 1),
           ComponentConfig{}
               .with_label("Brightness")
               .with_size(ComponentSize{pixels(340), pixels(36)}));
    button(ctx, mk(column.ent(), 2),
           ComponentConfig{}
               .with_label("Back")
               .with_size(ComponentSize{pixels(340), pixels(36)}));
  }
};

} // namespace settings_screen

std::unique_ptr<afterhours::SystemBase> make_settings() {
  return std::make_unique<settings_screen::Settings>();
}

} // namespace game
