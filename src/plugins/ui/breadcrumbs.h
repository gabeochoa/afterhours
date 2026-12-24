#pragma once

// Beside menu.h, not in imm_containers.h: the dropdowns are menu_list().

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../polyline.h"
#include "menu.h"

namespace afterhours {
namespace ui {
namespace imm {

struct BreadcrumbItem {
  std::string label;
  // May or may not include the segment itself.
  std::vector<std::string> siblings;
  // Unset looks up the label, which fails when two siblings share a name.
  std::optional<size_t> sibling_index;
};

struct BreadcrumbConfig {
  // Screen pixels; zero uses the component size (pinned, percent, expand).
  float max_width = 0.f;
  std::string overflow_label = "...";
  // (segment, sibling). The app rewrites the path; no callback, no chevrons.
  std::function<void(size_t, size_t)> on_sibling;
  ComponentConfig menu;  // row height/width and surface, as in menu_list
};

struct HasBreadcrumbState : BaseComponent {
  bool menu_open = false;
  int open_segment = -1;  // segment whose siblings are showing
  int open_hidden = -1;   // first hidden crumb of the showing "..."
};

namespace detail {

struct BreadcrumbEntry {
  bool overflow = false;
  size_t index = 0;
  std::vector<size_t> hidden;
  float cap = 0.f;  // label width to ellipsize to, 0 for natural
  RectangleType anchor{};
};

inline float breadcrumb_edge(const Size &size, float available,
                             float screen_w, float screen_h,
                             ScalingMode mode, float ui_scale) {
  switch (size.dim) {
  case Dim::Pixels:
  case Dim::ScreenPercent:
    return resolve_to_pixels(size, screen_w, mode, ui_scale, screen_h);
  case Dim::Percent:
    return size.value * available;
  case Dim::Text:
  case Dim::Children:
  case Dim::Expand:
  case Dim::None:
    return 0.f;
  }
  return 0.f;
}

}  // namespace detail

// Opening a dropdown isn't a change; picking a crumb or sibling is.
inline ElementResult breadcrumbs(HasUIContext auto &ctx, EntityParent ep_pair,
                                 const std::vector<BreadcrumbItem> &items,
                                 size_t &current_index,
                                 ComponentConfig config = ComponentConfig(),
                                 std::string_view separator = ">",
                                 BreadcrumbConfig options = {}) {
  auto [entity, parent] = deref(ep_pair);

  if (items.empty())
    return {false, entity};

  detail::clamp_selection_index(current_index, items.size(), "breadcrumbs");
  const size_t current = current_index;

  if (config.size.is_default) {
    auto &styling_defaults = UIStylingDefaults::get();
    if (auto def = styling_defaults.find_component_config(
            ComponentType::Breadcrumbs)) {
      config.size = def->size;
    } else {
      config.size = ComponentSize{children(), pixels(36.f)};
    }
  }
  if (!config.scaling_mode)
    config.scaling_mode = ctx.scaling_mode;
  const ScalingMode mode =
      config.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
  const bool adaptive = mode == ScalingMode::Adaptive;
  const float ui_scale = ctx.theme.ui_scale > 0.f ? ctx.theme.ui_scale : 1.f;
  const float px = adaptive ? ui_scale : 1.f;
  const float screen_w = std::max(1.f, ctx.screen_width);
  const float screen_h = std::max(1.f, ctx.screen_height);

  // Percent and expand() read last frame's parent rect, so an expanding
  // slot spends its first frame uncollapsed.
  float budget = options.max_width;
  if (budget <= 0.f) {
    const float parent_w = parent.template has<UIComponent>()
                               ? parent.template get<UIComponent>().rect().width
                               : 0.f;
    budget = config.size.x_axis.dim == Dim::Expand
                 ? parent_w
                 : detail::breadcrumb_edge(config.size.x_axis, parent_w,
                                           screen_w, screen_h, mode, ui_scale);
  }
  if (budget > 0.f)
    budget -= detail::breadcrumb_edge(config.padding.left, budget, screen_w,
                                      screen_h, mode, ui_scale) +
              detail::breadcrumb_edge(config.padding.right, budget, screen_w,
                                      screen_h, mode, ui_scale);

  // measure_config() shares layout's text cache; crumbs add 4px a side.
  const auto label_width = [&](std::string_view text) {
    ComponentConfig measured = config;
    measured.with_label(std::string(text))
        .with_size(ComponentSize{Size{Dim::Text}, config.size.y_axis});
    return measure_config(measured, 0.f).size.x + 8.f * px;
  };
  const auto has_siblings = [&](size_t i) {
    return options.on_sibling && items[i].siblings.size() > 1;
  };
  const float chevron_w = 20.f * px;
  const float separator_w = label_width(separator);
  const float overflow_w = label_width(options.overflow_label);
  const float gap = detail::breadcrumb_edge(config.flex_gap, budget, screen_w,
                                            screen_h, mode, ui_scale);
  std::vector<float> crumb_w(items.size());
  for (size_t i = 0; i < items.size(); ++i) {
    crumb_w[i] = label_width(items[i].label);
    // The current crumb is bold and measurement doesn't know that yet.
    if (i == current)
      crumb_w[i] *= 1.05f;
  }

  const auto entries_for = [&](const std::vector<size_t> &visible) {
    std::vector<detail::BreadcrumbEntry> entries;
    size_t next = 0;
    const auto hide_until = [&](size_t end) {
      if (end <= next)
        return;
      detail::BreadcrumbEntry hidden{.overflow = true, .index = next};
      for (size_t i = next; i < end; ++i)
        hidden.hidden.push_back(i);
      entries.push_back(std::move(hidden));
    };
    for (size_t index : visible) {
      hide_until(index);
      entries.push_back({.index = index});
      next = index + 1;
    }
    hide_until(items.size());
    return entries;
  };
  const auto total_width = [&](const std::vector<detail::BreadcrumbEntry> &entries) {
    float total = 0.f;
    size_t elements = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
      if (i)
        total += separator_w, ++elements;
      if (entries[i].overflow) {
        total += overflow_w;
        ++elements;
      } else {
        total += entries[i].cap > 0.f ? entries[i].cap
                                      : crumb_w[entries[i].index];
        ++elements;
        if (has_siblings(entries[i].index))
          total += chevron_w, ++elements;
      }
    }
    // Not elements-1: layout charges a gap before the menu holder too.
    return total + gap * static_cast<float>(elements);
  };

  // Home and current always survive. The rest return end-first, then
  // outward from current, each only if the whole trail still fits.
  std::vector<size_t> all(items.size());
  for (size_t i = 0; i < items.size(); ++i)
    all[i] = i;
  std::vector<detail::BreadcrumbEntry> entries;
  if (budget <= 0.f || total_width(entries_for(all)) <= budget) {
    entries = entries_for(all);
  } else {
    std::vector<size_t> visible{0};
    if (current != 0)
      visible.push_back(current);
    std::vector<size_t> wanted;
    wanted.push_back(items.size() - 1);
    for (size_t d = 1; d < items.size(); ++d) {
      if (current >= d)
        wanted.push_back(current - d);
      if (current + d < items.size())
        wanted.push_back(current + d);
    }
    for (size_t candidate : wanted) {
      if (std::find(visible.begin(), visible.end(), candidate) != visible.end())
        continue;
      std::vector<size_t> trial = visible;
      trial.push_back(candidate);
      std::sort(trial.begin(), trial.end());
      if (total_width(entries_for(trial)) <= budget)
        visible = std::move(trial);
    }
    std::sort(visible.begin(), visible.end());
    entries = entries_for(visible);

    // Still too wide: ellipsize labels rather than dropping a crumb.
    if (total_width(entries) > budget) {
      float labels = 0.f;
      for (const auto &entry : entries)
        if (!entry.overflow)
          labels += crumb_w[entry.index];
      const float room = budget - (total_width(entries) - labels);
      for (auto &entry : entries) {
        if (entry.overflow)
          continue;
        // No floor, or the trail goes straight back over budget.
        entry.cap = std::max(
            0.f, labels > 0.f ? crumb_w[entry.index] * room / labels : room);
      }
    }
  }

  std::string label_str = config.label;
  config.label = "";
  config.flex_direction = FlexDirection::Row;
  config.with_no_wrap();
  config.with_align_items(AlignItems::Center);
  config.with_color_usage(Theme::Usage::None);
  init_component(ctx, ep_pair, config, ComponentType::Breadcrumbs, false,
                 "breadcrumbs");
  auto &state = entity.template addComponentIfMissing<HasBreadcrumbState>();
  if (config.disabled)
    state.menu_open = false;

  bool changed = false;
  bool just_opened = false;
  size_t child_index = 0;
  const auto piece = [&](std::string name, std::string text) {
    auto c = ComponentConfig::inherit_from(config, std::move(name));
    c.with_size(ComponentSize{children(), config.size.y_axis})
        .with_label(std::move(text))
        .with_no_wrap()
        .with_padding(Padding::horizontal(pixels(4.f)));
    return c;
  };
  const auto toggle_menu = [&](int &mine, int &other, size_t index) {
    const bool was = state.menu_open && mine == static_cast<int>(index);
    other = -1;
    mine = was ? -1 : static_cast<int>(index);
    state.menu_open = !was;
    just_opened = state.menu_open;
  };

  for (size_t e = 0; e < entries.size(); ++e) {
    detail::BreadcrumbEntry &entry = entries[e];
    if (e) {
      div(ctx, mk(entity, child_index++),
          piece(fmt::format("breadcrumb_separator_{}", e - 1),
                std::string(separator))
              .with_custom_text_color(ctx.theme.font_muted)
              .with_skip_tabbing(true)
              .with_ignore_pointer_events());
    }

    if (entry.overflow) {
      auto more = button(
          ctx, mk(entity, child_index++),
          piece(fmt::format("breadcrumb_overflow_{}", entry.index),
                options.overflow_label)
              .with_custom_background(colors::transparent())
              .with_custom_text_color(ctx.theme.font_muted)
              .with_accessible(
                  AccessibleRole::Button,
                  fmt::format("{} hidden breadcrumbs", entry.hidden.size())));
      entry.anchor = more.cmp().rect();
      if (more && !config.disabled)
        toggle_menu(state.open_hidden, state.open_segment, entry.index);
      continue;
    }

    const size_t i = entry.index;
    const std::string &text = items[i].label;
    // ScreenPercent, not pixels(): Adaptive would scale it again.
    const ComponentSize crumb_size =
        entry.cap > 0.f
            ? ComponentSize{Size{.dim = Dim::ScreenPercent,
                                 .value = entry.cap / screen_w,
                                 .strictness = 1.f},
                            config.size.y_axis}
            : ComponentSize{children(), config.size.y_axis};
    Entity *crumb = nullptr;
    if (i == current) {
      auto current_el = div(
          ctx, mk(entity, child_index++),
          piece("breadcrumb_current", text)
              .with_size(crumb_size)
              .with_custom_text_color(ctx.theme.font)
              .with_font_weight(colors::FontWeight::Bold)
              .with_text_overflow(TextOverflow::Ellipsis)
              .with_skip_tabbing(true)
              .with_ignore_pointer_events()
              .with_accessible(AccessibleRole::Text, text));
      crumb = &current_el.ent();
    } else {
      auto button_el = button(
          ctx, mk(entity, child_index++),
          piece(fmt::format("breadcrumb_{}", i), text)
              .with_size(crumb_size)
              .with_custom_background(colors::transparent())
              .with_custom_text_color(ctx.theme.font_muted)
              .with_text_overflow(TextOverflow::Ellipsis));
      crumb = &button_el.ent();
      if (button_el && !config.disabled) {
        current_index = i;
        changed = true;
        state.menu_open = false;
        state.open_segment = state.open_hidden = -1;
      }
    }
    entry.anchor = crumb->template get<UIComponent>().rect();

    if (!has_siblings(i))
      continue;
    const Color chevron_color = ctx.theme.font_muted;
    const bool showing =
        state.menu_open && state.open_segment == static_cast<int>(i);
    auto chevron = button(
        ctx, mk(entity, child_index++),
        ComponentConfig::inherit_from(
            config, fmt::format("breadcrumb_siblings_{}", i))
            .with_size(ComponentSize{pixels(20.f), config.size.y_axis})
            .with_label("")
            .with_custom_background(colors::transparent())
            .without_border()
            .with_padding(Padding{})
            .with_accessible(AccessibleRole::Button, "Siblings of " + text)
            .with_on_draw_fg([chevron_color, showing](RectangleType r) {
              const float size = std::min(r.width, 9.f);
              polyline::draw_chevron_in_rect(
                  RectangleType{r.x + (r.width - size) * 0.5f,
                                r.y + (r.height - size) * 0.5f, size, size},
                  showing ? polyline::ChevronDirection::Up
                          : polyline::ChevronDirection::Down,
                  2.f, chevron_color);
            }));
    if (entry.anchor.width <= 0.f)
      entry.anchor = chevron.cmp().rect();
    if (chevron && !config.disabled)
      toggle_menu(state.open_segment, state.open_hidden, i);
  }

  detail::apply_accessibility(entity, config, AccessibleRole::Group, label_str,
                              items[current].label);

  // An open menu must still exist in this frame's trail, or it closes.
  std::vector<MenuItem> menu_items;
  RectangleType anchor = entity.template get<UIComponent>().rect();
  std::vector<size_t> hidden;
  std::optional<size_t> current_sibling;
  if (state.menu_open && state.open_segment >= 0) {
    const size_t segment = static_cast<size_t>(state.open_segment);
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto &e) {
      return !e.overflow && e.index == segment;
    });
    if (entry == entries.end() || !has_siblings(segment)) {
      state.menu_open = false;
      state.open_segment = -1;
    } else {
      anchor = entry->anchor;
      const BreadcrumbItem &item = items[segment];
      if (item.sibling_index && *item.sibling_index < item.siblings.size())
        current_sibling = item.sibling_index;
      else if (auto found = std::find(item.siblings.begin(), item.siblings.end(),
                                      item.label);
               found != item.siblings.end())
        current_sibling =
            static_cast<size_t>(found - item.siblings.begin());
      for (size_t i = 0; i < item.siblings.size(); ++i)
        menu_items.push_back(
            MenuItem::radio(item.siblings[i], current_sibling == i));
    }
  } else if (state.menu_open && state.open_hidden >= 0) {
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto &e) {
      return e.overflow && static_cast<int>(e.index) == state.open_hidden;
    });
    if (entry == entries.end()) {
      state.menu_open = false;
      state.open_hidden = -1;
    } else {
      anchor = entry->anchor;
      hidden = entry->hidden;
      for (size_t i : hidden)
        menu_items.push_back(MenuItem{items[i].label});
    }
  } else {
    state.menu_open = false;
  }

  ComponentConfig menu_config = options.menu;
  if (menu_config.size.is_default) {
    float widest = 0.f;
    for (const auto &item : menu_items)
      widest = std::max(widest, label_width(item.label));
    const float width =
        std::clamp(widest + (state.open_segment >= 0 ? 32.f * px : 0.f) + 24.f * px,
                   150.f * px, std::max(150.f * px, std::min(320.f * px, screen_w)));
    menu_config.with_size(ComponentSize{pixels(width / px), pixels(32.f)});
  }
  // Without this the rows take the button default, in primary blue.
  if (menu_config.color_usage == Theme::Usage::Default)
    menu_config.with_background(Theme::Usage::Surface);
  if (!menu_config.has_border())
    menu_config.with_border(ctx.theme.subtle_border(), 1.f);
  if (menu_config.font_size_is_default)
    menu_config.with_font(config.font_name, config.font_size);
  menu_config.with_render_layer(config.render_layer);

  // Called while closed too, so the holder exists before the first open.
  // menu_list closes itself on a choice, so remember what was showing.
  const int showing_segment = state.open_segment;
  const auto menu_pair = mk(entity, 10000);
  const int chosen = menu_list(ctx, menu_pair, menu_items, anchor,
                               state.menu_open, overlay::Placement::Below,
                               menu_config);
  if (just_opened && state.menu_open) {
    // The tray keeps its selection between menus; start on the current one.
    auto &holder = deref(menu_pair).first;
    if (holder.template has<HasMenuState>()) {
      auto panel = UICollectionHolder::getEntityForID(
          holder.template get<HasMenuState>().panel);
      if (panel.valid() && panel.asE().template has<HasTray>())
        panel.asE().template get<HasTray>().selection_index =
            static_cast<int>(current_sibling.value_or(0));
    }
  }
  if (!state.menu_open)
    state.open_segment = state.open_hidden = -1;

  if (chosen < 0)
    return {changed, entity, static_cast<int>(current_index)};

  if (!hidden.empty()) {
    if (static_cast<size_t>(chosen) < hidden.size()) {
      current_index = hidden[static_cast<size_t>(chosen)];
      changed = true;
    }
    return {changed, entity, static_cast<int>(current_index)};
  }
  if (showing_segment >= 0 &&
      current_sibling != static_cast<size_t>(chosen)) {
    current_index = static_cast<size_t>(showing_segment);
    changed = true;
    // Last, through a copy: the callback rewrites the path we're holding.
    if (auto callback = options.on_sibling)
      callback(current_index, static_cast<size_t>(chosen));
  }
  return {changed, entity, static_cast<int>(current_index)};
}

template <typename Container>
ElementResult breadcrumbs(HasUIContext auto &ctx, EntityParent ep_pair,
                          const Container &labels, size_t &current_index,
                          ComponentConfig config = ComponentConfig(),
                          std::string_view separator = ">",
                          BreadcrumbConfig options = {}) {
  std::vector<BreadcrumbItem> items;
  items.reserve(labels.size());
  for (const auto &label : labels)
    items.push_back({.label = std::string(label)});
  options.on_sibling = nullptr;
  return breadcrumbs(ctx, ep_pair, items, current_index, config, separator,
                     options);
}

}  // namespace imm
}  // namespace ui
}  // namespace afterhours
