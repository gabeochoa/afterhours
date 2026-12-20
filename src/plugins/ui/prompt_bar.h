#pragma once

#include <functional>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

#include "context.h"
#include "component_config.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"

namespace afterhours {
namespace ui {
namespace imm {

struct PromptItem {
  std::string key;
  std::string label;
  std::function<void()> on_press = {};
};

ElementResult keycap(UIContextCore &ctx, EntityParent ep_pair,
                     std::string_view key,
                     ComponentConfig config = ComponentConfig());

inline ElementResult keycap(HasUIContext auto &ctx, EntityParent ep_pair,
                            std::string_view key,
                            ComponentConfig config = ComponentConfig()) {
  return keycap(ctx.core(), ep_pair, key, std::move(config));
}

namespace detail {
ElementResult prompt_bar_impl(UIContextCore &ctx, EntityParent ep_pair,
                              std::span<const PromptItem> items,
                              ComponentConfig config,
                              ComponentConfig keycap_config,
                              ComponentConfig label_config);

inline ElementResult
prompt_bar_impl(HasUIContext auto &ctx, EntityParent ep_pair,
                std::span<const PromptItem> items, ComponentConfig config,
                ComponentConfig keycap_config, ComponentConfig label_config) {
  return prompt_bar_impl(ctx.core(), ep_pair, items, std::move(config),
                         std::move(keycap_config), std::move(label_config));
}
} // namespace detail

ElementResult prompt_bar(UIContextCore &ctx, EntityParent ep_pair,
                         std::span<const PromptItem> items,
                         ComponentConfig config = ComponentConfig(),
                         ComponentConfig keycap_config = ComponentConfig(),
                         ComponentConfig label_config = ComponentConfig());

inline ElementResult
prompt_bar(HasUIContext auto &ctx, EntityParent ep_pair,
           std::span<const PromptItem> items,
           ComponentConfig config = ComponentConfig(),
           ComponentConfig keycap_config = ComponentConfig(),
           ComponentConfig label_config = ComponentConfig()) {
  return prompt_bar(ctx.core(), ep_pair, items, std::move(config),
                    std::move(keycap_config), std::move(label_config));
}

ElementResult prompt_bar(UIContextCore &ctx, EntityParent ep_pair,
                         std::initializer_list<PromptItem> items,
                         ComponentConfig config = ComponentConfig(),
                         ComponentConfig keycap_config = ComponentConfig(),
                         ComponentConfig label_config = ComponentConfig());

inline ElementResult
prompt_bar(HasUIContext auto &ctx, EntityParent ep_pair,
           std::initializer_list<PromptItem> items,
           ComponentConfig config = ComponentConfig(),
           ComponentConfig keycap_config = ComponentConfig(),
           ComponentConfig label_config = ComponentConfig()) {
  return prompt_bar(ctx.core(), ep_pair, items, std::move(config),
                    std::move(keycap_config), std::move(label_config));
}

} // namespace imm
} // namespace ui
} // namespace afterhours

#ifndef AH_COMPILED
#include "prompt_bar_impl.h"
#endif
