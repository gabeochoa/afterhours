#pragma once

// setting_row template stays (ValueT); convenience rows instantiate here.

#include "setting_row.h"

namespace afterhours {

namespace ui {

namespace imm {

AH_DEF ElementResult setting_row_toggle(
    UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
    const std::string &label, bool &value, const std::string &icon,
    Color icon_color, ComponentConfig config, SettingRowConfig row_config) {
  row_config = detail::prepare_row(
      row_config, label, SettingRowControlType::Toggle, icon, icon_color);
  return setting_row(ctx, actions, ep_pair, row_config, &value, config);
}

AH_DEF ElementResult setting_row_stepper(
    UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
    const std::string &label, size_t &option_idx,
    const std::vector<std::string> &options, const std::string &icon,
    Color icon_color, ComponentConfig config, SettingRowConfig row_config) {
  row_config = detail::prepare_row(
      row_config, label, SettingRowControlType::Stepper, icon, icon_color);
  return setting_row(ctx, actions, ep_pair, row_config,
                     std::make_pair(&option_idx, options), config);
}

AH_DEF ElementResult setting_row_dropdown(
    UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
    const std::string &label, size_t &option_idx,
    const std::vector<std::string> &options, const std::string &icon,
    Color icon_color, ComponentConfig config, SettingRowConfig row_config) {
  row_config = detail::prepare_row(
      row_config, label, SettingRowControlType::Dropdown, icon, icon_color);
  return setting_row(ctx, actions, ep_pair, row_config,
                     std::make_pair(&option_idx, options), config);
}

AH_DEF ElementResult setting_row_slider(
    UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
    const std::string &label, float &value, const std::string &icon,
    Color icon_color, ComponentConfig config, SettingRowConfig row_config) {
  row_config = detail::prepare_row(
      row_config, label, SettingRowControlType::Slider, icon, icon_color);
  return setting_row(ctx, actions, ep_pair, row_config, &value, config);
}

AH_DEF ElementResult setting_row_integer(
    UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
    const std::string &label, int &value, int min_value, int max_value,
    const std::string &icon, Color icon_color, ComponentConfig config,
    SettingRowConfig row_config) {
  row_config = detail::prepare_row(
      row_config, label, SettingRowControlType::Integer, icon, icon_color);
  return setting_row(ctx, actions, ep_pair, row_config,
                     SettingRowInteger{&value, min_value, max_value}, config);
}

AH_DEF ElementResult setting_row_display(
    UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
    const std::string &label, const std::string &value, const std::string &icon,
    Color icon_color, ComponentConfig config, SettingRowConfig row_config) {
  row_config = detail::prepare_row(
      row_config, label, SettingRowControlType::Display, icon, icon_color);
  return setting_row(ctx, actions, ep_pair, row_config, value, config);
}

} // namespace imm

} // namespace ui

} // namespace afterhours
