#pragma once


#include <algorithm>
#include <string>
#include <vector>

#include "element_result.h"
#include "entity_management.h"
#include "setting_row.h"
#include "text_input/text_input.h"

namespace afterhours {
namespace ui {
namespace form {
using namespace imm;

inline ElementResult slider(HasUIContext auto &ctx, EntityParent ep_pair,
                            const std::string &label, float &value,
                            ComponentConfig config = ComponentConfig(),
                            SettingRowConfig row = SettingRowConfig(),
                            const std::string &icon = "") {
  return imm::setting_row_slider(ctx, ep_pair, label, value, icon,
                                 colors::soft_red, config, row);
}

inline ElementResult checkbox(HasUIContext auto &ctx, EntityParent ep_pair,
                              const std::string &label, bool &value,
                              ComponentConfig config = ComponentConfig()) {
  if (config.size.is_default)
    config.with_size(ComponentSize{pixels(300), pixels(44)});
  return imm::checkbox(ctx, ep_pair, value, config.with_label(label));
}

inline ElementResult toggle(HasUIContext auto &ctx, EntityParent ep_pair,
                            const std::string &label, bool &value,
                            ComponentConfig config = ComponentConfig(),
                            SettingRowConfig row = SettingRowConfig(),
                            const std::string &icon = "") {
  return imm::setting_row_toggle(ctx, ep_pair, label, value, icon,
                                 colors::soft_green, config, row);
}

inline ElementResult text(HasUIContext auto &ctx, EntityParent ep_pair,
                          const std::string &label, std::string &value,
                          ComponentConfig config = ComponentConfig()) {
  if (config.size.is_default)
    config.with_size(ComponentSize{pixels(300), pixels(44)});
  return imm::text_input(ctx, ep_pair, value, config.with_label(label));
}

inline ElementResult integer(HasUIContext auto &ctx, EntityParent ep_pair,
                             const std::string &label, int &value,
                             int min_value = 0, int max_value = 10,
                             ComponentConfig config = ComponentConfig(),
                             SettingRowConfig row = SettingRowConfig(),
                             const std::string &icon = "") {
  return imm::setting_row_integer(ctx, ep_pair, label, value, min_value,
                                  max_value, icon, colors::soft_blue, config,
                                  row);
}

}
}
}
