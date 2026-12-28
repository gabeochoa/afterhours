#pragma once

// Breadcrumbs: a navigation trail that still fits when the path gets deep.
//
// This lives beside menu.h rather than in imm_containers.h because the
// dropdowns are menu_list(), and menu.h is what includes the containers.
// immediate.h pulls it in, so the usual include still reaches it.
//
// Give the trail a width -- its own size, BreadcrumbConfig::max_width, or
// an expanding slot in a bar -- and the middle collapses behind a "..."
// button that lists what it hid. Give a segment its siblings and it grows
// a chevron that lists those instead. With neither, this draws exactly the
// row it always drew.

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
  // The other things this segment could have been: sibling folders, say.
  // Each name may or may not include the segment itself.
  std::vector<std::string> siblings;
  // Which sibling is current. Left unset, the widget looks for the label,
  // which is right until two siblings share a name.
  std::optional<size_t> sibling_index;
};

struct BreadcrumbConfig {
  // Screen pixels the trail may use. Zero takes the width from the
  // component config instead -- a pinned or screen-relative size, a
  // percent of the parent, or the parent itself for expand(). A trail
  // sized to its children has no width to respect and never collapses.
  float max_width = 0.f;
  std::string overflow_label = "...";
  // Called with (segment, sibling) when someone picks a different sibling.
  // The app owns the path, so it rewrites the labels and drops whatever
  // used to hang below that segment; the widget moves current_index onto
  // the segment and reports a change. Chevrons only appear when this is
  // set, because a dropdown that can't change anything is decoration.
  std::function<void(size_t, size_t)> on_sibling;
  ComponentConfig menu;  // row height/width and surface, as in menu_list
};

struct HasBreadcrumbState : BaseComponent {
  bool menu_open = false;
  int open_segment = -1;  // segment whose siblings are showing
  int open_hidden = -1;   // first hidden crumb of the showing "..."
};

namespace detail {

// One thing in the drawn trail: a crumb, or a "..." standing in for a run
// of them.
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

// The items form. `breadcrumbs(labels, ...)` below is the same widget with
// no siblings, so a labels-only trail still collapses and still offers the
// crumbs it hid.
//
// Returns a change when someone clicks a crumb, picks a hidden crumb, or
// picks a different sibling. Opening a dropdown isn't a change.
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

  // ---- How much room there is -------------------------------------------
  // Percent and expand() can only be answered by last frame's parent rect,
  // so a trail in an expanding slot spends its first frame uncollapsed and
  // settles on the second. A pinned width is right immediately.
  float budget = options.max_width;
  if (budget <= 0.f) {
    const float parent_w = parent.template has<UIComponent>()
                               ? parent.template get<UIComponent>().rect().width
                               : 0.f;
    switch (config.size.x_axis.dim) {
    case Dim::Pixels:
    case Dim::ScreenPercent:
      budget = resolve_to_pixels(config.size.x_axis, screen_w, mode, ui_scale,
                                 screen_h);
      break;
    case Dim::Percent:
      budget = config.size.x_axis.value * parent_w;
      break;
    case Dim::Expand:
      budget = parent_w;
      break;
    case Dim::Text:
    case Dim::Children:
    case Dim::None:
      budget = 0.f;
      break;
    }
  }
  if (budget > 0.f)
    budget -= detail::breadcrumb_edge(config.padding.left, budget, screen_w,
                                      screen_h, mode, ui_scale) +
              detail::breadcrumb_edge(config.padding.right, budget, screen_w,
                                      screen_h, mode, ui_scale);

  // ---- What each piece costs --------------------------------------------
  // measure_config() answers with the same text cache layout uses, and a
  // crumb is that text plus the 4px of padding on each side.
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
    for (size_t index : visible) {
      if (index > next) {
        detail::BreadcrumbEntry hidden{.overflow = true, .index = next};
        for (size_t i = next; i < index; ++i)
          hidden.hidden.push_back(i);
        entries.push_back(std::move(hidden));
      }
      entries.push_back({.index = index});
      next = index + 1;
    }
    if (next < items.size()) {
      detail::BreadcrumbEntry hidden{.overflow = true, .index = next};
      for (size_t i = next; i < items.size(); ++i)
        hidden.hidden.push_back(i);
      entries.push_back(std::move(hidden));
    }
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
    // Elements, not elements-1: the zero-size menu holder at the end is a
    // flex child too, and layout charges a gap in front of it.
    return total + gap * static_cast<float>(elements);
  };

  // ---- Which crumbs survive ---------------------------------------------
  // Home and wherever you are always do. The rest come back in order of
  // how much they tell you -- the end of the path, then outward from the
  // current crumb -- and each one only returns if the whole trail still
  // fits with it. For the usual case, current at the end, that's the
  // classic "Home > ... > Parent > Current".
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

    // Even home and current can be too wide for a narrow bar. Ellipsize
    // the labels rather than dropping one of them, since a truncated
    // "Quarterly rep..." still says where you are.
    if (total_width(entries) > budget) {
      float labels = 0.f;
      for (const auto &entry : entries)
        if (!entry.overflow)
          labels += crumb_w[entry.index];
      const float room = budget - (total_width(entries) - labels);
      for (auto &entry : entries) {
        if (entry.overflow)
          continue;
        // No floor: one here would put the trail straight back over its
        // budget, which is the thing this is trying to prevent.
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

  for (size_t e = 0; e < entries.size(); ++e) {
    detail::BreadcrumbEntry &entry = entries[e];
    if (e) {
      div(ctx, mk(entity, child_index++),
          ComponentConfig::inherit_from(
              config, fmt::format("breadcrumb_separator_{}", e - 1))
              .with_size(ComponentSize{children(), config.size.y_axis})
              .with_label(std::string(separator))
              .with_custom_text_color(ctx.theme.font_muted)
              .with_no_wrap()
              .with_padding(Padding::horizontal(pixels(4.f)))
              .with_skip_tabbing(true)
              .with_ignore_pointer_events());
    }

    if (entry.overflow) {
      auto more = button(
          ctx, mk(entity, child_index++),
          ComponentConfig::inherit_from(
              config, fmt::format("breadcrumb_overflow_{}", entry.index))
              .with_size(ComponentSize{children(), config.size.y_axis})
              .with_label(options.overflow_label)
              .with_custom_background(colors::transparent())
              .with_custom_text_color(ctx.theme.font_muted)
              .with_no_wrap()
              .with_padding(Padding::horizontal(pixels(4.f)))
              .with_accessible(
                  AccessibleRole::Button,
                  fmt::format("{} hidden breadcrumbs", entry.hidden.size())));
      entry.anchor = more.cmp().rect();
      if (more && !config.disabled) {
        const bool was = state.menu_open &&
                         state.open_hidden == static_cast<int>(entry.index);
        state.open_segment = -1;
        state.open_hidden = was ? -1 : static_cast<int>(entry.index);
        state.menu_open = !was;
        just_opened = state.menu_open;
      }
      continue;
    }

    const size_t i = entry.index;
    const std::string &text = items[i].label;
    // A capped crumb gets an exact screen-pixel width. pixels() would get
    // ui_scale applied again in Adaptive mode and undo the fitting.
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
          ComponentConfig::inherit_from(config, "breadcrumb_current")
              .with_size(crumb_size)
              .with_label(text)
              .with_custom_text_color(ctx.theme.font)
              .with_font_weight(colors::FontWeight::Bold)
              .with_no_wrap()
              .with_text_overflow(TextOverflow::Ellipsis)
              .with_padding(Padding::horizontal(pixels(4.f)))
              .with_skip_tabbing(true)
              .with_ignore_pointer_events()
              .with_accessible(AccessibleRole::Text, text));
      crumb = &current_el.ent();
    } else {
      auto button_el = button(
          ctx, mk(entity, child_index++),
          ComponentConfig::inherit_from(config,
                                        fmt::format("breadcrumb_{}", i))
              .with_size(crumb_size)
              .with_label(text)
              .with_custom_background(colors::transparent())
              .with_custom_text_color(ctx.theme.font_muted)
              .with_no_wrap()
              .with_text_overflow(TextOverflow::Ellipsis)
              .with_padding(Padding::horizontal(pixels(4.f))));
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
    if (chevron && !config.disabled) {
      state.open_hidden = -1;
      state.open_segment = showing ? -1 : static_cast<int>(i);
      state.menu_open = !showing;
      just_opened = state.menu_open;
    }
  }

  detail::apply_accessibility(entity, config, AccessibleRole::Group, label_str,
                              items[current].label);

  // ---- The one dropdown --------------------------------------------------
  // Resizing can hide the segment whose menu is open, and a new path can
  // take its siblings away, so an open menu has to be re-found in this
  // frame's trail or go away.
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
    // The mark column is a row tall, and a menu wider than its longest
    // folder just looks lost.
    const float width =
        std::clamp(widest + (state.open_segment >= 0 ? 32.f * px : 0.f) + 24.f * px,
                   150.f * px, std::max(150.f * px, std::min(320.f * px, screen_w)));
    menu_config.with_size(ComponentSize{pixels(width / px), pixels(32.f)});
  }
  // Otherwise the rows take the button default and a folder list arrives
  // in primary blue.
  if (menu_config.color_usage == Theme::Usage::Default)
    menu_config.with_background(Theme::Usage::Surface);
  if (!menu_config.has_border())
    menu_config.with_border(ctx.theme.subtle_border(), 1.f);
  if (menu_config.font_size_is_default)
    menu_config.with_font(config.font_name, config.font_size);
  menu_config.with_render_layer(config.render_layer);

  // Called even while closed: menu_list builds its holder either way, so
  // the first open already knows where on screen the trail is. Its tray is
  // also the whole keyboard story -- arrows and Enter come from
  // HandleTrayNavigation, Escape restores the button that opened it, and a
  // long sibling list scrolls inside the viewport.
  // menu_list closes itself on a choice, so remember what was showing.
  const int showing_segment = state.open_segment;
  const auto menu_pair = mk(entity, 10000);
  const int chosen = menu_list(ctx, menu_pair, menu_items, anchor,
                               state.menu_open, overlay::Placement::Below,
                               menu_config);
  if (just_opened && state.menu_open) {
    // Start on the sibling you're already in. The tray keeps its selection
    // between menus, so without this a second dropdown opens on whatever
    // row the first one left behind.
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
    return ElementResult{changed, entity, static_cast<int>(current_index)};

  if (!hidden.empty()) {
    if (static_cast<size_t>(chosen) < hidden.size()) {
      current_index = hidden[static_cast<size_t>(chosen)];
      changed = true;
    }
    return ElementResult{changed, entity, static_cast<int>(current_index)};
  }
  if (showing_segment >= 0 &&
      current_sibling != static_cast<size_t>(chosen)) {
    current_index = static_cast<size_t>(showing_segment);
    changed = true;
    // Last, and through a copy: the callback rewrites the path this call
    // is still holding a reference to.
    if (auto callback = options.on_sibling)
      callback(current_index, static_cast<size_t>(chosen));
  }
  return ElementResult{changed, entity, static_cast<int>(current_index)};
}

// Labels only. Same trail, same collapsing, no chevrons -- there are no
// siblings to offer.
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
