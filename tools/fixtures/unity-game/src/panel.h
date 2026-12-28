#pragma once

#include <initializer_list>
#include <memory>
#include <vector>

#include "screens.h"

#include <afterhours/src/plugins/ui.h>

namespace game {

// One panel per screen file: unity still groups six UI translation units.
inline std::unique_ptr<afterhours::SystemBase>
make_panel(ScreenState &state, int id, const char *name, float width,
           float button_height, std::initializer_list<const char *> labels) {
  struct Panel : afterhours::System<afterhours::ui::DefaultUIContext> {
    ScreenState *state;
    int id;
    const char *name;
    float width;
    float button_height;
    std::vector<const char *> labels;
    void for_each_with(afterhours::Entity &entity,
                       afterhours::ui::DefaultUIContext &ctx, float) override {
      using namespace afterhours;
      using namespace afterhours::ui;
      using namespace afterhours::ui::imm;
      state->frames++;
      auto column = div(
          ctx, mk(entity, id),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(width), children()})
              .with_flex_direction(FlexDirection::Column)
              .with_gap(pixels(8))
              .with_debug_name(name));
      int i = 0;
      for (const char *label : labels)
        state->last_button =
            button(ctx, mk(column.ent(), i++),
                   ComponentConfig{}.with_label(label).with_size(
                       ComponentSize{pixels(width), pixels(button_height)}))
                .ent()
                .id;
    }
  };
  auto panel = std::make_unique<Panel>();
  panel->state = &state;
  panel->id = id;
  panel->name = name;
  panel->width = width;
  panel->button_height = button_height;
  panel->labels = labels;
  return panel;
}

} // namespace game
