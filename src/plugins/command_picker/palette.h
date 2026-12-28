#pragma once

// A centred command palette over the Picker's ranking, for apps whose
// commands are callbacks rather than lines in a terminal::Console.
//
// panel() in ui.h remains the right thing inside a terminal: it executes a
// command line and shows the console's result. A document app usually has
// no console at all, and what it wants is the familiar overlay -- type,
// see the matches grouped by where they live, read what the selected one
// does, press Enter. This file adds that without touching Picker, so the
// ranking the panel uses is the ranking here, including whatever replaces
// its private matcher later.

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ui.h"
#include "../ui/overlay.h"

namespace afterhours::command_picker {

struct PaletteItem {
  // Searched along with the label and category, so "save-as" finds
  // "Save As..." even when the label is localised. It does not need to be
  // unique, although a stable id is what makes a rebind screen possible.
  std::string id;
  std::string label;     // falls back to id
  std::string category;  // empty items gather without a header
  std::string shortcut;  // display only; the app binds its own keys
  std::string description;  // the row's second line
  std::string preview;      // the pane; description stands in when empty
  std::function<void()> on_activate;
  // Disabled commands stay visible, because a palette is where people
  // learn that a command exists. The keyboard steps over them and Enter
  // cannot reach them; a missing callback is treated the same way rather
  // than closing the palette on nothing.
  bool enabled = true;
};

// One line of what is on screen, header or command. Headers exist only in
// this list, which is why selection can never land on one.
struct PaletteRow {
  bool header = false;
  std::string category;
  size_t item = 0;   // into Palette::items(), meaningless for a header
  size_t group = 0;
};

class Palette {
 public:
  Palette() = default;
  explicit Palette(std::vector<PaletteItem> items) {
    set_items(std::move(items));
  }

  // Call this when the app's commands change, or just before opening if
  // enabled/preview depend on live state. It is cheap enough for a command
  // table; it is not meant to run every frame over a file index.
  void set_items(std::vector<PaletteItem> items) {
    stored_items = std::move(items);
    stored_entries.clear();
    rows_by_entry.clear();
    stored_entries.reserve(stored_items.size());
    for (size_t i = 0; i < stored_items.size(); ++i) {
      const auto &item = stored_items[i];
      Entry entry{.command = item.id,
                  .label = item.label.empty() ? item.id : item.label,
                  .category = item.category,
                  .shortcut = item.shortcut};
      if (entry.label.empty()) entry.label = "(unnamed)";
      rows_by_entry[key(entry)].push_back(i);
      stored_entries.push_back(std::move(entry));
    }
    picker.set_entries(stored_entries);
    stored_rows.clear();
    selected_index.reset();
  }

  const std::vector<PaletteItem> &items() const { return stored_items; }
  std::string &query() { return picker.query; }
  const std::string &query() const { return picker.query; }
  const std::vector<PaletteRow> &rows() const { return stored_rows; }
  std::optional<size_t> selected_item() const { return selected_index; }

  const PaletteItem *selected() const {
    return selected_index ? &stored_items.at(*selected_index) : nullptr;
  }

  bool activatable(size_t item) const {
    return item < stored_items.size() && stored_items[item].enabled &&
           static_cast<bool>(stored_items[item].on_activate);
  }

  // Rank with the Picker, then group. A category takes the position of
  // its best match and the commands inside it keep their ranked order, so
  // the best match overall is still first and no header ever repeats --
  // sorting the groups alphabetically would bury it, and heading every
  // run would print "File" three times for one query.
  bool refresh() {
    if (!picker.refresh()) return false;

    std::vector<size_t> matched;
    matched.reserve(picker.count());
    std::unordered_map<std::string, size_t> taken;
    for (size_t i = 0; i < picker.count(); ++i) {
      // Picker hands back entries, and identical entries always match or
      // miss together, so the n-th match with a given entry is the n-th
      // item that produced it. Encoding an index into the command would
      // have made the index searchable.
      const std::string entry_key = key(picker.entry(i));
      const auto found = rows_by_entry.find(entry_key);
      if (found == rows_by_entry.end()) continue;
      size_t &next = taken[entry_key];
      if (next < found->second.size()) matched.push_back(found->second[next++]);
    }

    std::vector<std::string> categories;
    for (size_t item : matched)
      if (std::find(categories.begin(), categories.end(),
                    stored_items[item].category) == categories.end())
        categories.push_back(stored_items[item].category);

    stored_rows.clear();
    for (size_t group = 0; group < categories.size(); ++group) {
      if (!categories[group].empty())
        stored_rows.push_back({.header = true,
                         .category = categories[group],
                         .group = group});
      for (size_t item : matched)
        if (stored_items[item].category == categories[group])
          stored_rows.push_back({.category = categories[group],
                           .item = item,
                           .group = group});
    }
    reset_selection();
    return true;
  }

  void reset_selection() {
    selected_index.reset();
    for (const auto &row : stored_rows)
      if (!row.header && activatable(row.item)) {
        selected_index = row.item;
        return;
      }
  }

  // Only a command that's on screen and can run can be selected, so a
  // stale index from before a query change doesn't leave Enter armed.
  bool select_item(size_t item) {
    if (!activatable(item)) return false;
    for (const auto &row : stored_rows)
      if (!row.header && row.item == item) {
        selected_index = item;
        return true;
      }
    return false;
  }

  // Walks what's on screen, not the Picker's flat order: after grouping
  // those differ, and an arrow that jumps over the row under the cursor
  // feels broken however good the ranking was. Wraps, like Picker::move.
  void move(bool next) {
    std::vector<size_t> choices;
    for (const auto &row : stored_rows)
      if (!row.header && activatable(row.item)) choices.push_back(row.item);
    if (choices.empty()) {
      selected_index.reset();
      return;
    }
    const auto at = selected_index ? std::find(choices.begin(), choices.end(), *selected_index)
                              : choices.end();
    if (at == choices.end()) {
      selected_index = next ? choices.front() : choices.back();
      return;
    }
    const size_t i = static_cast<size_t>(at - choices.begin());
    selected_index = choices[next ? (i + 1) % choices.size()
                              : (i + choices.size() - 1) % choices.size()];
  }

  // The label the row shows, with the fallbacks applied.
  std::string_view label_of(size_t item) const {
    return item < stored_entries.size() ? std::string_view(stored_entries[item].label)
                                  : std::string_view{};
  }

 private:
  static std::string key(const Entry &entry) {
    std::string out;
    for (std::string_view field :
         {std::string_view(entry.command), std::string_view(entry.label),
          std::string_view(entry.category), std::string_view(entry.shortcut)}) {
      out += std::to_string(field.size());
      out += ':';
      out += field;
    }
    return out;
  }

  std::vector<PaletteItem> stored_items;
  std::vector<Entry> stored_entries;
  std::unordered_map<std::string, std::vector<size_t>> rows_by_entry;
  std::vector<PaletteRow> stored_rows;
  std::optional<size_t> selected_index;
  Picker picker;
};

struct PaletteConfig {
  // Surface, border, corner, shadow, font, size, render layer and debug
  // name come from here; the palette owns its own chrome, so layout fields
  // on it don't survive. A Percent size is a percent of the screen, since
  // the holder an overlay hangs from has no size to be a percent of, and
  // Children/Expand fall back to the default for that axis.
  ui::imm::ComponentConfig panel;
  Style style;  // search/row/selected_row/detail, as in panel()
  ui::imm::ComponentConfig header;
  ui::imm::ComponentConfig preview;
  Color backdrop = {0, 0, 0, 128};
  std::string placeholder = "Type a command...";
  std::string empty_text = "No matching commands";
  float preview_fraction = 0.38f;  // 0 hides the pane
  bool clear_query_on_open = true;
  bool close_on_activate = true;
  // Draw the pane yourself -- a file's first page, a colour, a snippet.
  // The entity is the pane, already sized and layered; capture the context
  // in the lambda the way tree_view's render_row does. It isn't called
  // when nothing is selected, so the empty state stays the palette's job.
  std::function<void(Entity &, const PaletteItem &)> render_preview;
};

namespace detail {

struct PaletteState : BaseComponent {
  bool was_open = false;
  bool focus_requested = false;
  EntityID panel = -1;
  EntityID search = -1;
  EntityID field = -1;
  EntityHandle restore_focus = EntityHandle::invalid();
  // Row heights the virtual list was last told about. Measured lists keep
  // their prefix index until a row is invalidated, and typing one letter
  // moves a header onto an index that used to hold a command.
  std::vector<float> row_heights;
};

// Overlay geometry is computed in screen pixels, then spelled as a screen
// fraction. pixels() would get ui_scale applied a second time in Adaptive
// mode and the panel would sit off-centre by exactly that factor.
inline ui::Size screen_px(float px, float screen) {
  return ui::Size{.dim = ui::Dim::ScreenPercent,
                  .value = screen > 0.f ? px / screen : 0.f,
                  .strictness = 1.f};
}

inline float palette_axis(const ui::Size &size, float screen, float screen_h,
                          ui::ScalingMode mode, float ui_scale, float fallback) {
  using namespace ui;
  switch (size.dim) {
  case Dim::Pixels:
  case Dim::ScreenPercent:
    return resolve_to_pixels(size, screen, mode, ui_scale, screen_h);
  case Dim::Percent:
    return size.value * screen;
  case Dim::Text:
  case Dim::Children:
  case Dim::Expand:
  case Dim::None:
    return fallback;
  }
  return fallback;
}

}  // namespace detail

// Draw the palette when `open`, and call it every frame either way: the
// closed call is what gives the holder a laid-out rect, so the first open
// lands in the middle of the screen instead of a parent offset away from
// it (the same reason menu_root is built while closed).
//
// Returns true on the frame a callback ran. Enter or a click runs the
// selected command and closes, Escape, a press outside and focus leaving
// all close without running anything, and every one of those puts focus
// back where it was when the palette opened. It isn't a modal -- there's
// no singleton to install and no input gate, so an app that wants the
// world to keep running behind it can, and one that doesn't should pause
// itself while `open` is true.
inline bool palette_overlay(ui::imm::HasUIContext auto &ctx,
                            ui::imm::EntityParent parent, Palette &palette,
                            bool &open, PaletteConfig config = {}) {
  using namespace ui;
  using namespace ui::imm;
  using Action = typename std::remove_reference_t<decltype(ctx)>::value_type;

  auto [entity, holder_parent] = deref(parent);
  (void)holder_parent;
  auto &state = entity.template addComponentIfMissing<detail::PaletteState>();
  const std::string name = config.panel.debug_name.empty()
                               ? std::string("command_palette")
                               : config.panel.debug_name;
  const int base_layer = config.panel.render_layer;
  init_component(ctx, parent,
                 ComponentConfig{}
                     .with_size({pixels(0.f), pixels(0.f)})
                     .with_transparent_bg()
                     .without_border()
                     .with_skip_tabbing(true)
                     .with_render_layer(base_layer)
                     .with_debug_name(name + "_root"),
                 ComponentType::Div, false, "command_palette_root");

  const auto hide = [&](EntityID id) {
    auto found = UICollectionHolder::getEntityForID(id);
    if (found.valid()) found.asE().template addComponentIfMissing<ShouldHide>();
  };
  // Closing restores focus before any callback runs, so a command that
  // opens a dialog or focuses a field gets the last word.
  const auto finish_close = [&] {
    open = false;
    state.was_open = false;
    state.focus_requested = false;
    if (ctx.focus_id == ctx.ROOT || ctx.focus_in_subtree(state.panel))
      ctx.restore_focus(state.restore_focus);
    hide(state.panel);
  };

  if (!open) {
    if (state.was_open) finish_close();
    return false;
  }

  bool reveal = false;
  bool ran = false;
  if (!state.was_open) {
    state.restore_focus = ctx.capture_focus();
    state.focus_requested = true;
    if (config.clear_query_on_open) palette.query().clear();
    palette.refresh();
    palette.reset_selection();
    reveal = true;
  } else {
    const bool inside = ctx.focus_in_subtree(state.panel);
    const bool outside_press = ctx.mouse.just_pressed &&
        !is_point_inside_entity_tree(state.panel, ctx.mouse.pos);
    if (inside && ctx.pressed(Action::MenuBack)) {
      finish_close();
      return false;
    }
    // A palette whose field an input gate wouldn't let us focus hasn't
    // lost focus yet, so don't dismiss it for that on the next frame.
    if (outside_press || (!inside && !state.focus_requested)) {
      finish_close();
      return false;
    }
    reveal = palette.refresh() || reveal;
    if (inside) {
      // Before the field is built: the text input consumes Enter as a
      // submit and would otherwise leave the palette looking at a press
      // that already happened.
      if (ctx.pressed(Action::WidgetUp)) { palette.move(false); reveal = true; }
      if (ctx.pressed(Action::WidgetDown)) { palette.move(true); reveal = true; }
      if (ctx.pressed(Action::WidgetPress) && palette.selected()) {
        // Copied, because the callback may rebuild the command table it
        // came from, and closing first leaves it a screen that's already
        // its own again.
        auto run = palette.selected()->on_activate;
        if (config.close_on_activate) {
          finish_close();
          run();
          return true;
        }
        run();
        ran = true;
        palette.refresh();
        reveal = true;
      }
    }
  }
  state.was_open = true;

  const float screen_w = std::max(1.f, ctx.screen_width);
  const float screen_h = std::max(1.f, ctx.screen_height);
  const ScalingMode mode =
      ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
  const bool adaptive = mode == ScalingMode::Adaptive;
  const float ui_scale = ctx.theme.ui_scale > 0.f ? ctx.theme.ui_scale : 1.f;
  const float unit = adaptive ? ui_scale : screen_h / 720.f;
  const auto sx = [&](float px) { return detail::screen_px(px, screen_w); };
  const auto sy = [&](float px) { return detail::screen_px(px, screen_h); };

  float panel_w = std::min(screen_w * 0.88f, 820.f * unit);
  float panel_h = std::min(screen_h * 0.82f, 520.f * unit);
  if (!config.panel.size.is_default) {
    panel_w = detail::palette_axis(config.panel.size.x_axis, screen_w, screen_h,
                                   mode, ui_scale, panel_w);
    panel_h = detail::palette_axis(config.panel.size.y_axis, screen_h, screen_h,
                                   mode, ui_scale, panel_h);
  }
  panel_w = std::clamp(panel_w, std::min(280.f * unit, screen_w), screen_w);
  panel_h = std::clamp(panel_h, std::min(220.f * unit, screen_h), screen_h);
  // Near the top rather than dead centre: the list grows downward from the
  // field your eyes are already on, and a centred panel moves that field
  // every time the window changes height.
  const float panel_x = (screen_w - panel_w) * 0.5f;
  const float panel_y = std::clamp(screen_h * 0.12f, 0.f, screen_h - panel_h);

  const float pad = 12.f * unit;
  const float gap = 8.f * unit;
  const float search_h = 44.f * unit;
  const float footer_h = 22.f * unit;
  const float body_h = std::max(40.f * unit,
                                panel_h - pad * 2.f - search_h - footer_h - gap * 2.f);
  const float fraction = std::clamp(config.preview_fraction, 0.f, 0.75f);
  // Below this the pane would take the labels' room to show a paragraph
  // nobody can read, so the list gets the whole panel.
  const bool show_preview = fraction > 0.f && panel_w >= 480.f * unit;
  const float inner_w = panel_w - pad * 2.f;
  const float preview_w = show_preview ? inner_w * fraction : 0.f;
  const float list_w = inner_w - preview_w - (show_preview ? gap : 0.f);

  const int layer = base_layer + overlay::OVERLAY_BASE;
  const RectangleType holder = entity.template get<UIComponent>().rect();

  auto backdrop = div(ctx, mk(entity, 0),
                      ComponentConfig{}
                          .with_size({sx(screen_w), sy(screen_h)})
                          .with_absolute_position(sx(-holder.x), sy(-holder.y))
                          .with_corner_radius(0.f)
                          .without_border()
                          .with_custom_background(config.backdrop)
                          .with_takes_focus(false)
                          .with_skip_tabbing(true)
                          .with_render_layer(layer - 1)
                          .with_debug_name(name + "_backdrop"));
  // Above everything behind it, so a press that dismisses the palette
  // isn't also the press that hit a button underneath.
  backdrop.ent().template addComponentIfMissing<HasClickListener>([](Entity &) {});

  ComponentConfig panel_config = config.panel;
  panel_config.label.clear();
  if (panel_config.font_size_is_default)
    panel_config.with_font_size(sy(20.f * unit));
  if (panel_config.color_usage == Theme::Usage::Default)
    panel_config.with_background(Theme::Usage::Surface);
  if (!panel_config.has_border())
    panel_config.with_border(ctx.theme.subtle_border(), 1.f);
  if (!panel_config.corner_radius.has_value())
    panel_config.with_corner_radius(ctx.theme.panel_corner_radius);
  if (!panel_config.has_shadow()) panel_config.with_soft_shadow(0.f, 10.f, 28.f);
  panel_config.with_size({sx(panel_w), sy(panel_h)})
      .with_absolute_position(sx(panel_x - holder.x), sy(panel_y - holder.y))
      .with_flex_direction(FlexDirection::Column)
      .with_no_wrap()
      .with_padding(Padding{.top = sy(pad), .left = sx(pad), .bottom = sy(pad), .right = sx(pad)})
      .with_gap(sy(gap))
      .with_skip_tabbing(true)
      .with_render_layer(layer)
      .with_accessible(AccessibleRole::Group, "Command palette")
      .with_accessible_value(palette.selected_item()
                                 ? std::string(palette.label_of(*palette.selected_item()))
                                 : std::string{})
      .with_debug_name(name);
  auto panel = div(ctx, mk(entity, 1), panel_config);
  state.panel = panel.ent().id;

  const auto base = ComponentConfig{}
                        .with_font(panel_config.font_name, panel_config.font_size)
                        .with_render_layer(layer)
                        .with_transparent_bg();
  const auto text_at = [&](float height, float font_px) {
    auto cfg = base;
    return cfg.with_size({percent(1.f), sy(height)})
        .with_font_size(sy(font_px))
        .with_alignment(TextAlignment::Left)
        .with_text_overflow(TextOverflow::Ellipsis)
        .with_ignore_pointer_events()
        .with_skip_tabbing(true);
  };

  auto search_config = base;
  auto field = afterhours::text_input::text_input(
      ctx, mk(panel.ent(), 0), palette.query(),
      search_config.with_size({sx(inner_w), sy(search_h)})
          .with_placeholder(config.placeholder)
          .with_escape_blurs(false)
          .apply_overrides(config.style.search)
          .with_debug_name(name + "_search"));
  state.search = field.ent().id;
  for (auto id : field.cmp().children) {
    auto found = UICollectionHolder::getEntityForID(id);
    if (!found || !found.asE().template has<InFocusCluster>()) continue;
    state.field = id;
    break;
  }
  if (state.focus_requested && ctx.is_input_allowed(state.field)) {
    ctx.set_focus(state.field);
    state.focus_requested = false;
  }
  // Typing happened inside the field, so rank again before drawing rows
  // that are one letter behind the query.
  reveal = palette.refresh() || reveal;

  auto body = div(ctx, mk(panel.ent(), 1),
                  ComponentConfig{}
                      .with_size({sx(inner_w), sy(body_h)})
                      .with_flex_direction(FlexDirection::Row)
                      .with_no_wrap()
                      .with_gap(sx(gap))
                      .with_transparent_bg()
                      .without_border()
                      .with_skip_tabbing(true)
                      .with_render_layer(layer)
                      .with_debug_name(name + "_body"));

  const float header_h = 30.f * unit;
  const float row_h = 56.f * unit;
  const bool empty = palette.rows().empty();
  std::vector<float> heights;
  if (empty)
    heights.push_back(std::min(body_h, 76.f * unit));
  else
    for (const auto &row : palette.rows())
      heights.push_back(row.header ? header_h : row_h);
  // The list scales row heights itself in Adaptive mode, so hand it the
  // number before that multiplication rather than after.
  const float list_scale = adaptive ? ui_scale : 1.f;

  auto list_parent = mk(body.ent(), 0);
  auto &list_entity = deref(list_parent).first;
  if (state.row_heights != heights) {
    invalidate_virtual_rows(list_entity, 0, heights.size());
    state.row_heights = heights;
  }
  if (reveal && palette.selected_item() &&
      list_entity.template has<HasScrollView>()) {
    float top = 0.f;
    for (size_t i = 0; i < palette.rows().size(); ++i) {
      if (!palette.rows()[i].header &&
          palette.rows()[i].item == *palette.selected_item())
        break;
      top += heights[i];
    }
    auto &scroll = list_entity.template get<HasScrollView>();
    const float view = scroll.viewport_or_zero().y > 0.f
                           ? scroll.viewport_or_zero().y
                           : body_h;
    if (top < scroll.scroll_offset.y) scroll.scroll_offset.y = top;
    if (top + row_h > scroll.scroll_offset.y + view)
      scroll.scroll_offset.y = std::max(0.f, top + row_h - view);
    scroll.scroll_target.y = scroll.scroll_offset.y;
    scroll.last_eased_offset.y = scroll.scroll_offset.y;
  }

  std::optional<size_t> clicked;
  auto list_config = base;
  virtual_list(
      ctx, list_parent, heights.size(),
      [&](size_t i) { return heights[i] / list_scale; },
      [&](size_t i, Entity &row) {
        if (empty) {
          div(ctx, mk(row, 0),
              text_at(heights[0], 16.f * unit)
                  .with_alignment(TextAlignment::Center)
                  .with_label(config.empty_text)
                  .with_custom_text_color(ctx.theme.font_muted)
                  .with_debug_name(name + "_empty"));
          return;
        }
        const PaletteRow &entry = palette.rows()[i];
        if (entry.header) {
          auto cfg = text_at(header_h, 16.f * unit);
          div(ctx, mk(row, 0),
              cfg.with_label(entry.category)
                  .with_font_weight(colors::FontWeight::Bold)
                  .with_custom_text_color(ctx.theme.font_muted)
                  .with_accessible(AccessibleRole::Text, entry.category)
                  .apply_overrides(config.header)
                  .with_debug_name(fmt::format("{}_header_{}", name, entry.group)));
          return;
        }

        const PaletteItem &item = palette.items()[entry.item];
        const bool can_run = palette.activatable(entry.item);
        const bool is_selected = palette.selected_item() == entry.item;
        auto row_config = base;
        row_config.with_size({percent(1.f), percent(1.f)})
            .with_corner_radius(ctx.theme.corner_radius.value_or(8.f))
            .without_border()
            .with_padding(Padding::horizontal(sx(10.f * unit)))
            .with_custom_hover_bg(ctx.theme.secondary)
            .with_disabled(!can_run);
        row_config = row_config.apply_overrides(config.style.row);
        if (is_selected) {
          row_config.with_custom_background(ctx.theme.secondary);
          row_config = row_config.apply_overrides(config.style.selected_row);
        }
        auto option = button(
            ctx, mk(row, 0),
            row_config.with_flex_direction(FlexDirection::Row)
                .with_no_wrap()
                .with_align_items(AlignItems::Center)
                .with_skip_tabbing(true)
                .with_accessible(AccessibleRole::Button,
                                 std::string(palette.label_of(entry.item)))
                .with_debug_name(fmt::format("{}_row_{}", name, entry.item)));

        const float shortcut_w = item.shortcut.empty() ? 0.f : 92.f * unit;
        auto column = div(ctx, mk(option.ent(), 0),
                          ComponentConfig{}
                              .with_size({sx(std::max(40.f * unit, list_w - shortcut_w - 36.f * unit)),
                                          sy(row_h)})
                              .with_flex_direction(FlexDirection::Column)
                              .with_no_wrap()
                              .with_justify_content(JustifyContent::Center)
                              .with_transparent_bg()
                              .without_border()
                              .with_ignore_pointer_events()
                              .with_skip_tabbing(true)
                              .with_render_layer(layer));
        div(ctx, mk(column.ent(), 0),
            text_at(item.description.empty() ? row_h : 30.f * unit, 20.f * unit)
                .with_label(std::string(palette.label_of(entry.item)))
                .with_custom_text_color(!can_run ? ctx.theme.font_muted
                                        : is_selected ? ctx.theme.accent
                                                      : ctx.theme.font));
        if (!item.description.empty()) {
          auto detail_config = text_at(22.f * unit, 16.f * unit);
          div(ctx, mk(column.ent(), 1),
              detail_config.with_label(item.description)
                  .with_custom_text_color(ctx.theme.font_muted)
                  .apply_overrides(config.style.detail));
        }
        if (!item.shortcut.empty())
          div(ctx, mk(option.ent(), 1),
              ComponentConfig{}
                  .with_size({sx(shortcut_w), sy(row_h)})
                  .with_font(panel_config.font_name, sy(16.f * unit))
                  .with_label(item.shortcut)
                  .with_alignment(TextAlignment::Right)
                  .with_text_overflow(TextOverflow::Ellipsis)
                  .with_custom_text_color(ctx.theme.font_muted)
                  .with_transparent_bg()
                  .without_border()
                  .with_ignore_pointer_events()
                  .with_skip_tabbing(true)
                  .with_render_layer(layer));
        if (option && can_run) clicked = entry.item;
      },
      list_config.with_size({sx(list_w), sy(body_h)})
          .with_scrollbar_gutter()
          .with_debug_name(name + "_list"));

  // A click is a selection too, so the pane describes the command that's
  // about to run rather than the one the keyboard left behind.
  if (clicked) palette.select_item(*clicked);

  if (show_preview) {
    auto pane_config = base;
    pane_config.with_size({sx(preview_w), sy(body_h)})
        .with_flex_direction(FlexDirection::Column)
        .with_no_wrap()
        .with_gap(sy(6.f * unit))
        .with_padding(Padding{.top = sy(14.f * unit), .left = sx(14.f * unit), .bottom = sy(14.f * unit), .right = sx(14.f * unit)})
        .with_corner_radius(ctx.theme.corner_radius.value_or(8.f))
        .with_custom_background(ctx.theme.background)
        .with_border(ctx.theme.subtle_border(), 1.f)
        .with_skip_tabbing(true);
    pane_config = pane_config.apply_overrides(config.preview);
    auto pane = div(ctx, mk(body.ent(), 1),
                    pane_config.with_debug_name(name + "_preview"));
    const PaletteItem *item = palette.selected();
    if (item && config.render_preview) {
      config.render_preview(pane.ent(), *item);
    } else if (item) {
      div(ctx, mk(pane.ent(), 0),
          text_at(32.f * unit, 25.f * unit)
              .with_label(std::string(palette.label_of(*palette.selected_item())))
              .with_font_weight(colors::FontWeight::Bold)
              .with_custom_text_color(ctx.theme.font)
              .with_debug_name(name + "_preview_title"));
      std::string where = item->category;
      if (!item->shortcut.empty())
        where += (where.empty() ? "" : "   ") + item->shortcut;
      div(ctx, mk(pane.ent(), 1),
          text_at(22.f * unit, 16.f * unit)
              .with_label(where)
              .with_custom_text_color(ctx.theme.accent)
              .with_debug_name(name + "_preview_where"));
      const std::string &words =
          item->preview.empty() ? item->description : item->preview;
      if (!words.empty())
      div(ctx, mk(pane.ent(), 2),
          ComponentConfig{}
              .with_size({sx(std::max(40.f * unit, preview_w - 28.f * unit)),
                          Size{Dim::Text}})
              .with_font(panel_config.font_name, sy(16.f * unit))
              .with_label(words)
              .with_alignment(TextAlignment::Left)
              .with_text_overflow(TextOverflow::Wrap)
              .with_custom_text_color(ctx.theme.font_muted)
              .with_transparent_bg()
              .without_border()
              .with_ignore_pointer_events()
              .with_skip_tabbing(true)
              .with_render_layer(layer)
              .with_debug_name(name + "_preview_text"));
    } else {
      div(ctx, mk(pane.ent(), 0),
          text_at(32.f * unit, 16.f * unit)
              .with_label(empty ? config.empty_text : std::string("Nothing here can run"))
              .with_custom_text_color(ctx.theme.font_muted)
              .with_debug_name(name + "_preview_empty"));
    }
  }

  auto footer = text_at(footer_h, 16.f * unit);
  div(ctx, mk(panel.ent(), 2),
      footer.with_size({sx(inner_w), sy(footer_h)})
          .with_label("Up/Down to move   Enter to run   Esc to close")
          .with_custom_text_color(ctx.theme.font_muted)
          .with_debug_name(name + "_footer"));

  if (!clicked) return ran;
  auto run = palette.items()[*clicked].on_activate;
  if (config.close_on_activate) finish_close();
  run();
  if (!config.close_on_activate) palette.refresh();
  return true;
}

}  // namespace afterhours::command_picker
