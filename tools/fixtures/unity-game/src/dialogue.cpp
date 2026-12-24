#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {
namespace dialogue_screen {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Dialogue : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ScreenState &state = dialogue_state();
    state.frames++;
    auto column = div(ctx, mk(entity, 5),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(420), children()})
                          .with_flex_direction(FlexDirection::Column)
                          .with_gap(pixels(8))
                          .with_debug_name("dialogue"));
    int i = 0;
    for (const char *label : {"Ask about the road", "Trade", "Leave"})
      state.last_button = button(ctx, mk(column.ent(), i++),
          ComponentConfig{}.with_label(label)
              .with_size(ComponentSize{pixels(420), pixels(44)})).ent().id;
  }
};

} // namespace dialogue_screen

ScreenState &dialogue_state() {
  static ScreenState state;
  return state;
}

std::unique_ptr<afterhours::SystemBase> make_dialogue() {
  return std::make_unique<dialogue_screen::Dialogue>();
}

} // namespace game
