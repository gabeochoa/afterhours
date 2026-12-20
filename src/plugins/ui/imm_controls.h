#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <chrono>
#include <fstream>
#include <span>
#include <string>
#include <utility>

#include "../../config.h"
#include "../../ecs.h"
#include "overlay.h"
#include "../input_system.h"
#include "component_init.h"
#include "components.h"
#include "element_result.h"
#include "measure_config.h"
#include "entity_management.h"
#include "fmt/format.h"
#include "rendering.h"
#include "rounded_corners.h"

#include "imm_primitives.h"
#include "imm_layout.h"

namespace afterhours {

namespace ui {

namespace imm {

ElementResult button(UIContextCore &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig());

ElementResult button(HasUIContext auto &ctx, EntityParent ep_pair,
                     ComponentConfig config = ComponentConfig()) {
  return button(ctx.core(), ep_pair, std::move(config));
}


ElementResult button_group(UIContextCore &ctx, EntityParent ep_pair,
                           detail::StringList labels,
                           ComponentConfig config = ComponentConfig());

template <typename Container>
ElementResult button_group(HasUIContext auto &ctx, EntityParent ep_pair,
                           const Container &labels,
                           ComponentConfig config = ComponentConfig()) {
  return button_group(ctx.core(), ep_pair, detail::string_list(labels),
                      std::move(config));
}


ElementResult checkbox(UIContextCore &ctx, EntityParent ep_pair, bool &value,
                       ComponentConfig config = ComponentConfig());

ElementResult checkbox(HasUIContext auto &ctx, EntityParent ep_pair,
                       bool &value,
                       ComponentConfig config = ComponentConfig()) {
  return checkbox(ctx.core(), ep_pair, value, std::move(config));
}

template <size_t Size>
ElementResult
checkbox_group(UIContextCore &ctx, EntityParent ep_pair,
               std::bitset<Size> &values,
               const std::array<std::string_view, Size> &labels = {{}},
               std::pair<int, int> min_max = {-1, -1},
               ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);

  auto max_height = config.size.y_axis;
  config.size.y_axis = children();
  init_component(ctx, ep_pair, config, ComponentType::CheckboxGroup, false,
                 "checkbox_group");
  config.size.y_axis = max_height;

  int count = (int)values.count();

  const auto should_disable = [min_max, count](bool value) -> bool {
    // we should disable, if not checked and we are at the cap
    bool at_cap = !value && min_max.second != -1 && count >= min_max.second;
    // we should disable, if checked and we are at the min
    bool at_min = value && min_max.first != -1 && count <= min_max.first;
    return at_cap || at_min;
  };

  bool changed = false;
  for (size_t i = 0; i < values.size(); ++i) {
    bool value = values.test(i);

    if (checkbox(
            ctx, mk(entity, i), value,
            ComponentConfig::inherit_from(config,
                                          fmt::format("checkbox row {}", i))
                .with_size(config.size)
                .with_label(i < labels.size() ? std::string(labels[i]) : "")
                .with_color_usage(Theme::Usage::None)
                .with_flex_direction(FlexDirection::Row)
                .with_disabled(should_disable(value))
                .with_render_layer(config.render_layer))) {
      changed = true;
      if (value)
        values.set(i);
      else
        values.reset(i);
    }
  }

  return {changed, entity, values};
}

template <size_t Size>
ElementResult
checkbox_group(HasUIContext auto &ctx, EntityParent ep_pair,
               std::bitset<Size> &values,
               const std::array<std::string_view, Size> &labels = {{}},
               std::pair<int, int> min_max = {-1, -1},
               ComponentConfig config = ComponentConfig()) {
  return checkbox_group(ctx.core(), ep_pair, values, labels, min_max,
                        std::move(config));
}


/// Radio button group - single-select with circular indicators
/// Note: Parent should have FlexDirection::Column for vertical layout
ElementResult radio_group(UIContextCore &ctx, EntityParent ep_pair,
                          std::span<const std::string_view> labels,
                          size_t &selected_index,
                          ComponentConfig config = ComponentConfig());

template <size_t N>
ElementResult radio_group(HasUIContext auto &ctx, EntityParent ep_pair,
                          const std::array<std::string_view, N> &labels,
                          size_t &selected_index,
                          ComponentConfig config = ComponentConfig()) {
  return radio_group(ctx.core(), ep_pair, labels, selected_index,
                     std::move(config));
}


/// iOS-style pill toggle switch with sliding knob.
///
/// For a simple circle toggle with check/X indicator, use checkbox()
/// with .with_rounded_corners(RoundedCorners().all_round()).
ElementResult toggle_switch(UIContextCore &ctx, EntityParent ep_pair,
                            bool &value,
                            ComponentConfig config = ComponentConfig());

ElementResult toggle_switch(HasUIContext auto &ctx, EntityParent ep_pair,
                            bool &value,
                            ComponentConfig config = ComponentConfig()) {
  return toggle_switch(ctx.core(), ep_pair, value, std::move(config));
}


} // namespace imm

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "imm_controls_impl.h"
#endif
