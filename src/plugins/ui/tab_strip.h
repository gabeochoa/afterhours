#pragma once

// An editor's tab strip: documents with names the strip can hold onto, a
// dot for unsaved work, a close box, an overflow menu when the bar runs
// out of room, and drags that reorder.
//
// tab_container is the other widget, and it stays what it was. A settings
// screen wants equal labels that always fit; an editor wants tabs that
// keep a readable width, give up and hide the rest, and ask before a
// document goes away. Those are different enough that squeezing both into
// one call would have left the simple one carrying knobs it never reads,
// so the strip is a second entry point over the same colours, the same
// menu list and the same drag groups.
//
// The strip never edits the caller's model. Closing is a request,
// because only the app knows whether an unsaved document gets a prompt,
// and reordering arrives as an event, because the app may keep its tabs
// somewhere other than a vector. apply_tab_reorder() is there for the
// common case where it doesn't.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "menu.h"

namespace afterhours {
namespace ui {
namespace imm {

struct TabItem {
  // Stable for the document, and unique within the strip. Two files can
  // both be called notes.md; the drag preview and the events below tell
  // them apart by this, not by the label.
  std::string id;
  std::string label; // empty shows the id
  bool dirty = false;
  bool closable = true;

  const std::string &shown_label() const {
    return label.empty() ? id : label;
  }
};

// Somebody pressed a tab's close box. Nothing has closed yet.
struct TabCloseRequest {
  size_t index;
  std::string id;
  bool dirty;
};

// A drag landed. `to` is the insertion point in the model once the tab
// at `from` is out, which is the shape erase-then-insert wants, and both
// are model indices even when half the tabs are in the overflow menu.
struct TabReorder {
  size_t from;
  size_t to;
  std::string id;
};

struct TabStripConfig {
  // Tabs shrink toward the floor as documents pile up, then the rest go
  // into the overflow menu rather than every label turning to ellipses.
  // The ceiling keeps two documents from stretching across a wide window.
  float min_tab_width = 132.f;
  float max_tab_width = 196.f;
  float overflow_width = 44.f;
  // No callback, no affordance: a close box that closes nothing and a
  // drag with nowhere to land would both be lying about what they do.
  std::function<void(const TabCloseRequest &)> on_close;
  std::function<void(const TabReorder &)> on_reorder;
};

// Move the tab and keep `active` pointing at whatever it pointed at,
// whether that's the tab that moved or one it stepped over. Out of range
// is refused whole, since a half-applied reorder loses a document.
inline bool apply_tab_reorder(std::vector<TabItem> &tabs, size_t &active,
                              const TabReorder &move) {
  if (move.from >= tabs.size() || move.to >= tabs.size())
    return false;
  TabItem moved = std::move(tabs[move.from]);
  tabs.erase(tabs.begin() + static_cast<long>(move.from));
  tabs.insert(tabs.begin() + static_cast<long>(move.to), std::move(moved));
  if (active == move.from)
    active = move.to;
  else if (move.from < active && move.to >= active)
    active--;
  else if (move.from > active && move.to <= active)
    active++;
  return true;
}

struct HasTabStripState : BaseComponent {
  bool overflow_open = false;
  // The strip shows a contiguous window and slides it as little as it
  // can: picking a hidden tab brings it into view, but a resize that
  // still fits the active tab doesn't reshuffle what's on screen.
  size_t first_visible = 0;
  // Last frame's window and group, because a drop is reported after
  // layout and read on the next build. Translating it against this
  // frame's window would move the wrong document whenever the two differ.
  size_t last_first = 0;
  size_t last_visible = 0;
  std::string group_id;
  EntityID group = -1;
};

namespace detail {

// How wide the caller made the strip, in the units TabStripConfig speaks.
// Last layout wins, since a percent or an expand only becomes a number
// there; before any layout a pixel size is all we have, and with neither
// the strip shows everything for one frame and corrects itself.
inline float tab_strip_available(const Entity &entity,
                                 const ComponentConfig &config, float scale) {
  if (entity.has<UIComponent>()) {
    const float w = entity.get<UIComponent>().rect().width;
    if (w > 0.f)
      return w / std::max(scale, 0.01f);
  }
  if (config.size.x_axis.dim == Dim::Pixels && config.size.x_axis.value > 0.f)
    return config.size.x_axis.value;
  return 0.f;
}

inline size_t tab_strip_capacity(float available, size_t count,
                                 const TabStripConfig &strip) {
  const float floor_w = std::max(strip.min_tab_width, 1.f);
  if (available <= 0.f || static_cast<float>(count) * floor_w <= available)
    return count;
  const float room = available - std::max(strip.overflow_width, 0.f);
  return std::max<size_t>(
      1, static_cast<size_t>(std::floor(std::max(room, 0.f) / floor_w)));
}

} // namespace detail

/// Editor tabs over `tabs`, with `active_tab` owned by the caller and
/// updated on selection, the way tab_container does it. Returns true when
/// the selection changed on this build.
///
/// ```cpp
/// TabStripConfig strip;
/// strip.on_close = [&](const TabCloseRequest &r) { ask_or_close(r); };
/// strip.on_reorder = [&](const TabReorder &m) {
///   apply_tab_reorder(documents, active, m);
/// };
/// tab_strip(ctx, mk(parent), documents, active, strip,
///           ComponentConfig{}.with_size({percent(1.f), pixels(40)}));
/// ```
///
/// Reorders are delivered before the strip builds, so a model the callback
/// rearranges is what gets drawn. A close request arrives after it builds,
/// which means a document the callback erases disappears next frame
/// rather than halfway through the row that is reading it. Drag motion
/// comes from the caller's config: with_drag_motion() lifts tab previews
/// exactly as it lifts cards.
inline ElementResult
tab_strip(HasUIContext auto &ctx, EntityParent ep_pair,
          const std::vector<TabItem> &tabs, size_t &active_tab,
          TabStripConfig strip = TabStripConfig(),
          ComponentConfig config = ComponentConfig(),
          ComponentConfig active_config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  auto &state = entity.template addComponentIfMissing<HasTabStripState>();

  // A drop from last frame, translated against last frame's window. Only
  // this strip's own reorders are taken out of the queue; a card dropped
  // in a list elsewhere on screen still belongs to whoever owns it.
  if (strip.on_reorder && state.last_visible > 0) {
    if (auto *drags = EntityHelper::get_singleton_cmp<DragGroupState>()) {
      std::vector<TabReorder> moves;
      std::erase_if(drags->events, [&](const DragGroupState::Event &e) {
        if (e.source_group != state.group || e.target_group != state.group)
          return false;
        if (e.source_index < 0 || e.target_index < 0 ||
            static_cast<size_t>(e.source_index) >= state.last_visible ||
            static_cast<size_t>(e.target_index) >= state.last_visible)
          return true; // ours, but it no longer names a tab
        const size_t from = state.last_first + static_cast<size_t>(e.source_index);
        moves.push_back(TabReorder{
            from, state.last_first + static_cast<size_t>(e.target_index),
            from < tabs.size() ? tabs[from].id : std::string{}});
        return true;
      });
      for (const auto &move : moves)
        if (move.from < tabs.size())
          strip.on_reorder(move);
    }
  }

  if (config.size.is_default) {
    auto &defaults = UIStylingDefaults::get();
    if (auto def = defaults.find_component_config(ComponentType::TabContainer))
      config.size = def->size;
    else
      config.size = ComponentSize(percent(1.0f), pixels(48.f));
  }
  const bool adaptive =
      config.scaling_mode.value_or(ctx.scaling_mode.value_or(
          UIStylingDefaults::get().scaling_mode)) == ScalingMode::Adaptive;
  const float available = detail::tab_strip_available(
      entity, config, adaptive ? ctx.theme.ui_scale : 1.f);
  const auto caller_corners = config.rounded_corners; // init fills a default
  // The drag settings describe the row of tabs, not the bar that also
  // holds the overflow button. If they stayed on the outer config the bar
  // itself would become a drag group and the overflow button a tab.
  std::optional<DragMotion> motion = config.drag_motion;
  std::string group_id = config.drag_group_id;
  std::optional<std::vector<std::string>> accept = config.drag_accept_from;
  config.draggable_children = false;
  config.drag_group_id.clear();
  config.drag_accept_from.reset();
  config.drag_motion.reset();
  config.flex_direction = FlexDirection::Row;
  config.with_color_usage(Theme::Usage::None);
  init_component(ctx, ep_pair, config, ComponentType::TabContainer, false,
                 "tab_strip");

  if (tabs.empty()) {
    state.overflow_open = false;
    state.last_visible = 0;
    return ElementResult{false, entity, -1};
  }
  detail::clamp_selection_index(active_tab, tabs.size(), "tab_strip");

  const size_t capacity =
      std::min(tabs.size(), detail::tab_strip_capacity(available, tabs.size(), strip));
  const bool overflowing = capacity < tabs.size();
  // Slide the window only as far as the active tab makes us.
  state.first_visible =
      std::min(state.first_visible, tabs.size() - capacity);
  if (active_tab < state.first_visible)
    state.first_visible = active_tab;
  if (active_tab >= state.first_visible + capacity)
    state.first_visible = active_tab + 1 - capacity;
  const size_t first = state.first_visible;

  const float floor_w = std::max(strip.min_tab_width, 1.f);
  const float ceiling = std::max(strip.max_tab_width, floor_w);
  const float room = available > 0.f
                         ? available - (overflowing ? strip.overflow_width : 0.f)
                         : static_cast<float>(capacity) * floor_w;
  const float tab_width =
      std::clamp(room / static_cast<float>(capacity), floor_w, ceiling);
  // A window too narrow for even the floor still has to show the active
  // tab and the menu, so that one tab takes what's left instead.
  const float shown_width =
      available > 0.f && room < floor_w ? std::max(room, 48.f) : tab_width;

  auto row_config =
      ComponentConfig::inherit_from(config, "tab_strip_row")
          .with_size(ComponentSize{expand(), config.size.y_axis})
          .with_flex_direction(FlexDirection::Row)
          .without_border()
          .with_transparent_bg()
          .with_skip_tabbing(true);
  if (strip.on_reorder) {
    // A strip of its own, as tab_container does it, so a list item can't
    // be dropped in and become a document.
    if (group_id.empty())
      group_id = fmt::format("tab-strip:{}", entity.id);
    row_config.with_drag_group_id(group_id);
    row_config.with_drag_accept_from(
        accept.value_or(std::vector<std::string>{group_id}));
    if (motion)
      row_config.with_drag_motion(*motion);
  }
  auto row = div(ctx, mk(entity, 0), row_config);
  state.group = row.ent().id;
  state.group_id = group_id;
  state.last_first = first;
  state.last_visible = capacity;

  bool changed = false;
  std::optional<TabCloseRequest> close;

  for (size_t slot = 0; slot < capacity; slot++) {
    const size_t i = first + slot;
    const TabItem &tab = tabs[i];
    const bool is_active = i == active_tab;
    // tab_container's colours, deliberately: the two widgets may sit in
    // one app, and an active tab shouldn't change meaning between them.
    const Color tab_bg =
        is_active ? ctx.theme.surface
                  : colors::darken(ctx.theme.background, 0.92f);
    const Color tab_text = is_active ? ctx.theme.font : ctx.theme.font_muted;
    const Color underline =
        is_active ? ctx.theme.accent : colors::darken(ctx.theme.background, 0.80f);

    auto tab_config =
        ComponentConfig::inherit_from(config, fmt::format("tab_strip_tab_{}", i))
            .with_size(ComponentSize{pixels(shown_width), config.size.y_axis})
            .with_flex_direction(FlexDirection::Row)
            .with_align_items(AlignItems::Center)
            // A button's default padding would leave the label a
            // fraction of the tab; the dot and close box are the padding.
            .with_padding(Padding::horizontal(pixels(2.f)))
            .disable_rounded_corners()
            .with_custom_background(tab_bg)
            .without_border()
            // Inactive tabs sit close to the background by design, so a
            // divider is what says where one document ends.
            .with_border_right(ctx.theme.control_border(tab_bg), pixels(1.f))
            .with_border_bottom(underline, pixels(is_active ? 4.f : 1.f))
            .with_accessible(AccessibleRole::Tab, tab.shown_label())
            .with_accessible_value(tab.dirty ? "unsaved" : "");
    if (caller_corners)
      tab_config.with_rounded_corners(*caller_corners);
    if (is_active)
      tab_config.apply_overrides_from(active_config);

    // Identity by document, scoped by strip: the preview that flies home
    // is the tab that left, and another strip's notes.md isn't this one.
    auto el = button(ctx, mk_item(row.ent(), fmt::format("{}:{}", entity.id, tab.id)),
                     tab_config);
    if (el && !is_active) {
      active_tab = i;
      changed = true;
    }

    // The dot gets its column whether or not it paints, so a label does
    // not jump sideways the moment somebody types.
    const bool dirty = tab.dirty;
    const Color dot = ctx.theme.accent;
    auto dot_config =
        ComponentConfig::inherit_from(config, fmt::format("tab_strip_dirty_{}", i))
            .with_size(ComponentSize{pixels(16.f), percent(1.f)})
            .without_border()
            .with_transparent_bg()
            .with_ignore_pointer_events()
            .with_skip_tabbing(true);
    if (dirty)
      dot_config.with_on_draw_fg([dot](RectangleType r) {
        afterhours::draw_circle_v(
            {r.x + r.width * 0.5f + 2.f, r.y + r.height * 0.5f}, 3.5f, dot);
      });
    div(ctx, mk(el.ent(), 0), dot_config);

    // A number, not expand(): layout gives a hidden subtree no space to
    // expand into, and the dragged tab is hidden for the whole drag, so
    // its preview came out with the label collapsed and the close box
    // sitting on the dot. The strip knows every width here anyway.
    const bool shown_close = tab.closable && strip.on_close;
    const float label_width = std::max(
        0.f, shown_width - 4.f - 16.f - (shown_close ? 28.f : 0.f));
    div(ctx, mk(el.ent(), 1),
        ComponentConfig::inherit_from(config, fmt::format("tab_strip_label_{}", i))
            .with_size(ComponentSize{pixels(label_width), percent(1.f)})
            .with_label(tab.shown_label())
            .with_alignment(TextAlignment::Left)
            .with_custom_text_color(tab_text)
            .with_text_overflow(TextOverflow::Ellipsis)
            .with_no_wrap()
            .without_border()
            .with_transparent_bg()
            .with_ignore_pointer_events()
            .with_skip_tabbing(true));

    if (shown_close) {
      const Color mark = tab_text;
      auto close_el = button(
          ctx, mk(el.ent(), 2),
          ComponentConfig::inherit_from(config,
                                        fmt::format("tab_strip_close_{}", i))
              .with_size(ComponentSize{pixels(28.f), pixels(28.f)})
              .with_padding(Padding::all(pixels(0.f)))
              .without_border()
              .with_transparent_bg()
              .with_accessible(AccessibleRole::Button,
                               fmt::format("Close {}", tab.shown_label()))
              // Drawn, not typed: a multiplication sign is missing from
              // plenty of fonts an app might register, and a hollow box
              // is a poor way to learn that.
              .with_on_draw_fg([mark](RectangleType r) {
                const float s = std::min(r.width, r.height) * 0.18f;
                const float cx = r.x + r.width * 0.5f;
                const float cy = r.y + r.height * 0.5f;
                afterhours::draw_line_ex({cx - s, cy - s}, {cx + s, cy + s},
                                         1.6f, mark);
                afterhours::draw_line_ex({cx - s, cy + s}, {cx + s, cy - s},
                                         1.6f, mark);
              }));
      if (close_el)
        close = TabCloseRequest{i, tab.id, tab.dirty};
    }
  }

  if (!overflowing) {
    state.overflow_open = false;
  } else {
    std::vector<size_t> hidden;
    for (size_t i = 0; i < tabs.size(); i++)
      if (i < first || i >= first + capacity)
        hidden.push_back(i);

    auto overflow = button(
        ctx, mk(entity, 1),
        ComponentConfig::inherit_from(config, "tab_strip_overflow")
            .with_size(ComponentSize{pixels(strip.overflow_width),
                                     config.size.y_axis})
            .with_padding(Padding::all(pixels(0.f)))
            .disable_rounded_corners()
            .with_label(fmt::format("+{}", hidden.size()))
            .with_custom_background(colors::darken(ctx.theme.background, 0.92f))
            .with_custom_text_color(ctx.theme.font_muted)
            .with_border_bottom(colors::darken(ctx.theme.background, 0.80f),
                                pixels(1.f))
            .with_accessible(AccessibleRole::Dropdown,
                             fmt::format("{} more tabs", hidden.size())));
    if (overflow)
      state.overflow_open = !state.overflow_open;

    // The hidden documents, in model order, through the shared menu so
    // flipping near an edge and dismissal behave as they do everywhere.
    std::vector<MenuItem> items;
    items.reserve(hidden.size());
    for (size_t i : hidden)
      items.push_back(MenuItem{tabs[i].shown_label(),
                               tabs[i].dirty ? "unsaved" : "", false, false});
    const float row_h = config.size.y_axis.dim == Dim::Pixels &&
                                config.size.y_axis.value > 0.f
                            ? std::min(config.size.y_axis.value, 36.f)
                            : 32.f;
    auto menu_config =
        ComponentConfig::inherit_from(config, "tab_strip_menu")
            .with_size(ComponentSize{pixels(std::max(ceiling + 72.f, 220.f)),
                                     pixels(row_h)})
            // inherit_from doesn't carry colour usage, and menu rows left
            // on the button default come out primary blue to a row.
            .with_color_usage(Theme::Usage::None)
            .with_border(ctx.theme.control_border(ctx.theme.surface),
                         pixels(1.f));
    const int chosen =
        menu_list(ctx, mk(entity, 2), items,
                  overflow.ent().template get<UIComponent>().rect(),
                  state.overflow_open, overlay::Placement::Below, menu_config);
    if (chosen >= 0 && static_cast<size_t>(chosen) < hidden.size()) {
      active_tab = hidden[static_cast<size_t>(chosen)];
      changed = true;
    }
  }

  // After the build, on purpose: the callback may erase the document, and
  // the row above is still reading the vector it would erase from.
  if (close && strip.on_close)
    strip.on_close(*close);
  return ElementResult{changed, entity, static_cast<int>(active_tab)};
}

} // namespace imm
} // namespace ui
} // namespace afterhours
