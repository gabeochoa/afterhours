#pragma once

#include "tooltip.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_set>

#include "../../config.h"
#include "../../ecs.h"
#include "../color.h"
#include "../texture_manager.h"
#include "../window_manager.h"
#include "accessibility.h"
#include "arabic_shaping.h"
#include "component_config.h"
#include "components.h"
#include "context.h"
#include "selectable_text.h"
#include "entity_management.h"
#include "fmt/format.h"

namespace afterhours {

namespace ui {

// Definition of UIContextCore::styling_defaults() (declared in context.h).
// On the core rather than the shell, so it is one function and not one per
// host enum; UIContext<InputAction>::styling_defaults() still names it.
inline imm::UIStylingDefaults &UIContextCore::styling_defaults() {
  return imm::UIStylingDefaults::get();
}

namespace imm {

// Implementation of UIStylingDefaults methods that depend on ComponentConfig
inline UIStylingDefaults &
UIStylingDefaults::set_component_config(ComponentType component_type,
                                        const ComponentConfig &config) {
  component_configs[component_type] = config;
  return *this;
}

// The optional-returning version below copies a whole ComponentConfig, three
// strings and a vector, every time a widget asks for its type's defaults.
inline const ComponentConfig *
UIStylingDefaults::find_component_config(ComponentType component_type) const {
  auto it = component_configs.find(component_type);
  return it != component_configs.end() ? &it->second : nullptr;
}

inline std::optional<ComponentConfig>
UIStylingDefaults::get_component_config(ComponentType component_type) const {
  auto it = component_configs.find(component_type);
  if (it != component_configs.end()) {
    return it->second;
  }
  return std::nullopt;
}

inline bool
UIStylingDefaults::has_component_defaults(ComponentType component_type) const {
  return component_configs.find(component_type) != component_configs.end();
}

inline void UIStylingDefaults::merge_with_defaults_into(
    ComponentType component_type, ComponentConfig &config) const {
  const ComponentConfig *defaults = find_component_config(component_type);

  if (config.font_name == UIComponent::UNSET_FONT &&
      default_font_name != UIComponent::UNSET_FONT) {
    config.font_name = default_font_name;
  }

  // Apply default font size only if the user didn't explicitly set one
  // (via with_font_size, with_font_tier, or with_font)
  if (config.font_size_is_default &&
      default_font_name != UIComponent::UNSET_FONT) {
    config.font_size = default_font_size;
  }

  if (defaults) {
    ComponentConfig merged = defaults->apply_overrides(config);
    config = std::move(merged);
  }
}

inline ComponentConfig
UIStylingDefaults::merge_with_defaults(ComponentType component_type,
                                       const ComponentConfig &config) const {
  ComponentConfig result = config;
  merge_with_defaults_into(component_type, result);
  return result;
}

namespace detail {

// Borrowed lists, so a widget over a caller's container compiles once.
//
// A dropdown's options arrive as a vector<string> in one game, an
// array<string_view, 3> in the next and a deque in a test, and none of
// that is the widget's business. Materialising a vector<string> or a
// vector<string_view> to say so would allocate every frame for a list that
// is already sitting there, so the shell hands over a count, the container
// and one function pointer instead. Synchronous and borrowed, like
// UIActionPort: the container outlives the call because the caller owns it
// and is in the middle of building the widget.
//
// Indexing walks from begin(). That is O(1) for the containers these
// widgets are actually given and O(n) for a list, whose labels a menu was
// going to walk anyway; nothing here is a virtual list.
struct StringList {
  size_t count = 0;
  const void *data = nullptr;
  std::string_view (*at_fn)(const void *, size_t) = nullptr;

  [[nodiscard]] size_t size() const { return count; }

  [[nodiscard]] bool empty() const { return count == 0; }

  [[nodiscard]] std::string_view operator[](size_t index) const {
    return at_fn(data, index);
  }

  // Only where state keeps its own copy, and only on the frame it is made.
  [[nodiscard]] std::vector<std::string> to_strings() const {
    std::vector<std::string> out;
    out.reserve(count);
    for (size_t i = 0; i < count; i++)
      out.emplace_back((*this)[i]);
    return out;
  }
};

template <typename Container> StringList string_list(const Container &items) {
  return {std::size(items), &items, [](const void *data, size_t index) {
            const auto &container = *static_cast<const Container *>(data);
            return std::string_view(*std::next(
                std::begin(container), static_cast<std::ptrdiff_t>(index)));
          }};
}

// The same thing where the element is not a string and copying one per row
// would copy its strings with it: menu items and sprite frames.
template <typename Item> struct ItemList {
  size_t count = 0;
  const void *data = nullptr;
  const Item &(*at_fn)(const void *, size_t) = nullptr;

  [[nodiscard]] size_t size() const { return count; }

  [[nodiscard]] bool empty() const { return count == 0; }

  [[nodiscard]] const Item &operator[](size_t index) const {
    return at_fn(data, index);
  }
};

template <typename Item, typename Container>
ItemList<Item> item_list(const Container &items) {
  return ItemList<Item>{std::size(items), &items,
                        [](const void *data, size_t index) -> const Item & {
                          const auto &container =
                              *static_cast<const Container *>(data);
                          return *std::next(std::begin(container),
                                            static_cast<std::ptrdiff_t>(index));
                        }};
}

// A label per index, for the stepper whose options are a count rather than
// a list. A function pointer rather than std::function: it is called a
// few times in the middle of one widget and owns nothing.
struct LabelSource {
  void *context = nullptr;
  std::string (*call_fn)(void *, size_t) = nullptr;

  std::string operator()(size_t index) const { return call_fn(context, index); }
};

template <typename Fn> LabelSource label_source(Fn &fn) {
  return {&fn, [](void *context, size_t index) {
            return std::string((*static_cast<Fn *>(context))(index));
          }};
}

// RTL mirroring (RtlWords pseudo-locale): the start side is the right.
// Per-unit motion configs are exempt, like the text transform: their
// spans and layout index into the original string and direction.
inline bool rtl_mirroring(const ComponentConfig &config) {
  return !config.unit_motion.has_value() && !config.pseudo_locale_exempt &&
         UIStylingDefaults::get().pseudo_locale == PseudoLocale::RtlWords;
}

void overwrite_defaults(UIContextCore &ctx, ComponentConfig &config,
                        ComponentType component_type,
                        bool enable_color = false);

inline void overwrite_defaults(HasUIContext auto &ctx, ComponentConfig &config,
                               ComponentType component_type,
                               bool enable_color = false) {
  overwrite_defaults(ctx.core(), config, component_type, enable_color);
}

AccessibleRole default_accessible_role(ComponentType type);

void apply_accessibility(Entity &entity, const ComponentConfig &config,
                         AccessibleRole fallback_role,
                         std::string_view label_for_name = "",
                         std::string_view value = "");

void apply_flags(Entity &entity, const ComponentConfig &config);

void apply_layout(Entity &entity, const ComponentConfig &config);

// Resolve the ScalingMode cascade: component > screen > app default.
// Called during component initialization to stamp the resolved mode onto
// the UIComponent so the autolayout system can read it without context.
void resolve_scaling_mode(Entity &entity, const UIContextCore &ctx,
                          const ComponentConfig &config);

template <typename InputAction>
inline void resolve_scaling_mode(Entity &entity,
                                 const UIContext<InputAction> &ctx,
                                 const ComponentConfig &config) {
  resolve_scaling_mode(entity, ctx.core(), config);
}

void apply_label(UIContextCore &ctx, Entity &entity,
                 const ComponentConfig &config);

inline void apply_label(HasUIContext auto &ctx, Entity &entity,
                        const ComponentConfig &config) {
  apply_label(ctx.core(), entity, config);
}

struct ConfiguredTexture : BaseComponent {};

void apply_texture(Entity &entity, const ComponentConfig &config);

inline void apply_shadow(Entity &entity, const ComponentConfig &config) {
  if (auto *hs = entity.toggleComponent<HasShadow>(config.has_shadow()))
    hs->shadow = config.shadow_config.value();
}

inline void apply_glow(Entity &entity, const ComponentConfig &config) {
  if (auto *hg = entity.toggleComponent<HasGlow>(config.has_glow()))
    hg->glow = config.glow_config.value();
}

inline void apply_border(Entity &entity, const ComponentConfig &config) {
  if (auto *hb = entity.toggleComponent<HasBorder>(config.has_border()))
    hb->border = config.border_config.value();
}

inline void apply_bevel(Entity &entity, const ComponentConfig &config) {
  entity.toggleComponent<HasBevelBorder>(
      config.has_bevel(),
      config.has_bevel() ? config.bevel_config.value() : BevelBorder{});
}

inline void apply_gradient_line(Entity &entity, const ComponentConfig &config) {
  if (auto *g =
          entity.toggleComponent<HasGradient>(config.gradient.has_value()))
    static_cast<GradientFill &>(*g) = *config.gradient;
  if (auto *l = entity.toggleComponent<HasLine>(!config.lines.empty()))
    l->lines = config.lines;
}

inline void apply_on_draw(Entity &entity, const ComponentConfig &config) {
  if (auto *hod = entity.toggleComponent<HasOnDraw>(
          config.on_draw_bg || config.on_draw_fg || config.on_draw_over)) {
    hod->bg = config.on_draw_bg;
    hod->fg = config.on_draw_fg;
    hod->over = config.on_draw_over;
  }
}

void apply_render_layer(UIContextCore &ctx, Entity &entity, Entity &parent,
                        const ComponentConfig &config);

inline void apply_render_layer(HasUIContext auto &ctx, Entity &entity,
                               Entity &parent, const ComponentConfig &config) {
  apply_render_layer(ctx.core(), entity, parent, config);
}

inline void apply_nine_slice(Entity &entity, const ComponentConfig &config) {
  if (auto *hn =
          entity.toggleComponent<HasNineSliceBorder>(config.has_nine_slice()))
    hn->nine_slice = config.nine_slice_config.value();
}

// Most of this already behaves as an overlay: every field guards on has_value()
// or a sentinel, so an unset one is skipped. A few branches instead force a
// reset, which is what stops a reused entity keeping last frame's state. Pass
// overlay=true to skip those and apply only what the config explicitly
// set — see apply_restyle().
void apply_visuals(UIContextCore &ctx, Entity &entity,
                   const ComponentConfig &config, bool overlay = false);

inline void apply_visuals(HasUIContext auto &ctx, Entity &entity,
                          const ComponentConfig &config, bool overlay = false) {
  apply_visuals(ctx.core(), entity, config, overlay);
}

// Overlay a config onto an element that already exists: applies every field
// apply_visuals can detect as explicitly set, leaves the rest alone. Layout
// enums and plain bools have no "unset" value, so they are not restylable.
//
// Call this from the build pass. It relies on the element's own config having
// re-applied (and reset) first this frame, which is what makes a conditional
// restyle revert on its own when the condition goes false.
void apply_restyle(UIContextCore &ctx, Entity &entity,
                   const ComponentConfig &config);

inline void apply_restyle(HasUIContext auto &ctx, Entity &entity,
                          const ComponentConfig &config) {
  apply_restyle(ctx.core(), entity, config);
}

bool add_missing_components(UIContextCore &ctx, Entity &entity, Entity &parent,
                            const ComponentConfig &config,
                            const std::string &debug_name = "",
                            ComponentType component_type = ComponentType::Div);

inline bool
add_missing_components(HasUIContext auto &ctx, Entity &entity, Entity &parent,
                       const ComponentConfig &config,
                       const std::string &debug_name = "",
                       ComponentType component_type = ComponentType::Div) {
  return add_missing_components(ctx.core(), entity, parent, config, debug_name,
                                component_type);
}

// Validate ComponentConfig for common issues.
// Only runs when validation mode is Warn or Strict.
void validate_config(const ComponentConfig &config,
                     const std::string &debug_name);

} // namespace detail

bool init_component(UIContextCore &ctx, EntityParent ep_pair,
                    ComponentConfig &config, ComponentType component_type,
                    bool enable_color = false,
                    const std::string &debug_name = "");

inline bool init_component(HasUIContext auto &ctx, EntityParent ep_pair,
                           ComponentConfig &config,
                           ComponentType component_type,
                           bool enable_color = false,
                           const std::string &debug_name = "") {
  return init_component(ctx.core(), ep_pair, config, component_type,
                        enable_color, debug_name);
}

// The callback runs here and is not kept, so it stays the lambda the
// widget wrote rather than a std::function built per component per frame.
template <typename Component, typename Cb, typename... CArgs>
Component &init_state(Entity &entity, Cb &&cb, CArgs &&...args) {
  auto &cmp =
      entity.addComponentIfMissing<Component>(std::forward<CArgs>(args)...);
  cb(cmp);
  return cmp;
}

} // namespace imm

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "component_init_impl.h"
#endif
