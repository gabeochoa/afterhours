#pragma once

#include <array>
#include <memory>

#include <afterhours/src/plugins/ui.h>

namespace game {

// One panel per translation unit: the fixture needs several UI files.
inline std::unique_ptr<afterhours::SystemBase>
make_panel(int id, const char *name, float width, float button_height,
           std::array<const char *, 3> labels) {
  struct Panel : afterhours::System<afterhours::ui::DefaultUIContext> {
    int id;
    const char *name;
    float width;
    float button_height;
    std::array<const char *, 3> labels;
    void for_each_with(afterhours::Entity &entity,
                       afterhours::ui::DefaultUIContext &ctx, float) override {
      using namespace afterhours;
      using namespace afterhours::ui;
      using namespace afterhours::ui::imm;
      auto column = div(
          ctx, mk(entity, id),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(width), children()})
              .with_flex_direction(FlexDirection::Column)
              .with_gap(pixels(8))
              .with_debug_name(name));
      int i = 0;
      for (const char *label : labels)
        button(ctx, mk(column.ent(), i++),
                    ComponentConfig{}.with_label(label).with_size(
                        ComponentSize{pixels(width), pixels(button_height)}));
    }
  };
  auto panel = std::make_unique<Panel>();
  panel->id = id;
  panel->name = name;
  panel->width = width;
  panel->button_height = button_height;
  panel->labels = labels;
  return panel;
}

} // namespace game
