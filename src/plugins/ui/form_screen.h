#pragma once

// A table of bindings becomes a screen.
//
// The leaves already existed -- setting_row, dropdown, text_input, scroll
// views -- but every game still hand-wrote the layer above them: split a
// window into N rows, repeat the label/control block N times, wire each
// field by hand, notice changes by hand. Pharmasea's settings layer is 551
// lines of exactly that, and its lobby list advances a y cursor in a loop.
//
//   std::vector<form::Field> fields{
//       form::field_section("Audio"),
//       form::field_slider("Master volume", data.master_volume),
//       form::field_dropdown("Language", languages, data.language),
//       form::field_toggle("Fullscreen", data.fullscreen)
//           .with_on_change([&] { apply_display(); }),
//   };
//   auto r = form::settings_screen(ctx, mk(root), {.title = "Settings"},
//                                  fields);
//   if (r.changed) save();
//   if (r.back) leave();
//
// Fields are rebuilt every frame like everything else imm: the descriptor is
// a table of pointers into the game's data, never a copy of it, so an
// external write shows up next frame and a control edit lands in the data
// the same frame. Labels arrive already translated -- the game owns its
// string table, this owns the rows.

#include <functional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "form.h"

namespace afterhours::ui::form {

struct Field {
  struct Section {};
  struct Slider { float *value; };
  struct Toggle { bool *value; };
  struct Checkbox { bool *value; };
  struct Integer { int *value; int lo; int hi; };
  struct Options { size_t *index; std::vector<std::string> options; bool dropdown; };
  struct Text { std::string *value; };
  struct Display { std::string value; };
  using Control =
      std::variant<Section, Slider, Toggle, Checkbox, Integer, Options,
                   Text, Display>;

  std::string label;
  Control control = Section{};
  std::string icon;
  std::function<void()> on_change;

  Field &with_on_change(std::function<void()> fn) {
    on_change = std::move(fn);
    return *this;
  }
  Field &with_icon(std::string text) {
    icon = std::move(text);
    return *this;
  }
};

inline Field field_section(std::string title) {
  return {std::move(title), Field::Section{}, {}, {}};
}
inline Field field_slider(std::string label, float &value) {
  return {std::move(label), Field::Slider{&value}, {}, {}};
}
inline Field field_toggle(std::string label, bool &value) {
  return {std::move(label), Field::Toggle{&value}, {}, {}};
}
inline Field field_checkbox(std::string label, bool &value) {
  return {std::move(label), Field::Checkbox{&value}, {}, {}};
}
inline Field field_integer(std::string label, int &value, int lo, int hi) {
  return {std::move(label), Field::Integer{&value, lo, hi}, {}, {}};
}
inline Field field_dropdown(std::string label,
                            std::vector<std::string> options, size_t &index) {
  return {std::move(label),
          Field::Options{&index, std::move(options), true}, {}, {}};
}
inline Field field_stepper(std::string label,
                           std::vector<std::string> options, size_t &index) {
  return {std::move(label),
          Field::Options{&index, std::move(options), false}, {}, {}};
}
inline Field field_text(std::string label, std::string &value) {
  return {std::move(label), Field::Text{&value}, {}, {}};
}
inline Field field_display(std::string label, std::string value) {
  return {std::move(label), Field::Display{std::move(value)}, {}, {}};
}

namespace detail_screen {
// The bound value, comparable across one render. Change detection lives here
// once instead of in every screen: controls differ in whether they report a
// change on the frame they make it, the data never lies.
using Snapshot = std::variant<std::monostate, float, bool, int, size_t,
                              std::string>;
inline Snapshot snapshot_of(const Field &f) {
  return std::visit(
      [](const auto &c) -> Snapshot {
        using T = std::decay_t<decltype(c)>;
        if constexpr (std::is_same_v<T, Field::Slider>) return *c.value;
        else if constexpr (std::is_same_v<T, Field::Toggle> ||
                           std::is_same_v<T, Field::Checkbox>) return *c.value;
        else if constexpr (std::is_same_v<T, Field::Integer>) return *c.value;
        else if constexpr (std::is_same_v<T, Field::Options>) return *c.index;
        else if constexpr (std::is_same_v<T, Field::Text>) return *c.value;
        else return std::monostate{};
      },
      f.control);
}
} // namespace detail_screen

// One field as one row. Returns whether the bound data changed this frame,
// and runs the field's on_change when it did.
inline bool render_field(HasUIContext auto &ctx, EntityParent ep_pair,
                         const Field &f) {
  const auto before = detail_screen::snapshot_of(f);
  SettingRowConfig row;
  row.row_spacing = 2.f;
  std::visit(
      [&](const auto &c) {
        using T = std::decay_t<decltype(c)>;
        if constexpr (std::is_same_v<T, Field::Section>) {
          imm::label(ctx, ep_pair, f.label,
                     ComponentConfig{}
                         .with_size(ComponentSize{percent(1.f), pixels(30)})
                         .with_font_size(19.f)
                         .with_debug_name("form_section"));
        } else if constexpr (std::is_same_v<T, Field::Slider>) {
          imm::setting_row_slider(ctx, ep_pair, f.label, *c.value, f.icon,
                                  colors::soft_red, ComponentConfig{}, row);
        } else if constexpr (std::is_same_v<T, Field::Toggle>) {
          imm::setting_row_toggle(ctx, ep_pair, f.label, *c.value, f.icon,
                                  colors::soft_green, ComponentConfig{}, row);
        } else if constexpr (std::is_same_v<T, Field::Checkbox>) {
          checkbox(ctx, ep_pair, f.label, *c.value,
                   ComponentConfig{}.with_size(
                       ComponentSize{percent(1.f), pixels(44)}));
        } else if constexpr (std::is_same_v<T, Field::Integer>) {
          imm::setting_row_integer(ctx, ep_pair, f.label, *c.value, c.lo,
                                   c.hi, f.icon, colors::soft_blue,
                                   ComponentConfig{}, row);
        } else if constexpr (std::is_same_v<T, Field::Options>) {
          // An index past a shrunk option list (resolutions, languages)
          // clamps here rather than in every caller.
          if (!c.options.empty() && *c.index >= c.options.size())
            *c.index = c.options.size() - 1;
          if (c.dropdown)
            imm::setting_row_dropdown(ctx, ep_pair, f.label, *c.index,
                                      c.options, f.icon, colors::soft_blue,
                                      ComponentConfig{}, row);
          else
            imm::setting_row_stepper(ctx, ep_pair, f.label, *c.index,
                                     c.options, f.icon, colors::soft_blue,
                                      ComponentConfig{}, row);
        } else if constexpr (std::is_same_v<T, Field::Text>) {
          auto line = imm::hstack(
              ctx, ep_pair,
              ComponentConfig{}
                  .with_size(ComponentSize{percent(1.f), pixels(48)})
                  .with_gap(pixels(12)));
          imm::label(ctx, mk(line.ent(), 0), f.label,
                     ComponentConfig{}
                         .with_size(ComponentSize{expand(1.f), percent(1.f)})
                         .with_font_size(22.f));
          imm::text_input(ctx, mk(line.ent(), 1), *c.value,
                          ComponentConfig{}.with_size(
                              ComponentSize{pixels(320), pixels(44)}));
        } else if constexpr (std::is_same_v<T, Field::Display>) {
          imm::setting_row_display(ctx, ep_pair, f.label, c.value, f.icon,
                                   colors::soft_purple, ComponentConfig{}, row);
        }
      },
      f.control);
  const bool changed = detail_screen::snapshot_of(f) != before;
  if (changed && f.on_change)
    f.on_change();
  return changed;
}

// The fields as a column. Row identity is the field's position, which is
// what a settings table wants: inserting a field mid-table in a later build
// is a new screen, not a reorder to track.
inline bool fields(HasUIContext auto &ctx, Entity &parent,
                   const std::vector<Field> &table) {
  bool changed = false;
  for (size_t i = 0; i < table.size(); ++i)
    changed |= render_field(ctx, mk(parent, static_cast<EntityID>(i)),
                            table[i]);
  return changed;
}

struct ScreenConfig {
  std::string title;
  std::string back_label = "Back";
  std::string reset_label; // empty: no button
  std::string save_label;  // empty: no button (the common case: save on change)
  ComponentConfig panel = ComponentConfig{};
};

struct ScreenResult {
  bool changed = false;
  bool back = false;
  bool reset = false;
  bool save = false;
  Entity *body = nullptr; // the scrolling column, for anything extra
};

// Title, scrolling body, footer. The body scrolls as a whole so a table that
// outgrows the window needs no second layout, and the footer is outside the
// scroll so Back is always reachable.
inline ScreenResult settings_screen(HasUIContext auto &ctx,
                                    EntityParent ep_pair,
                                    const ScreenConfig &screen,
                                    const std::vector<Field> &table) {
  ComponentConfig panel = screen.panel;
  if (panel.size.is_default)
    panel.with_size(ComponentSize{percent(1.f), percent(1.f)});
  panel.with_flex_direction(FlexDirection::Column)
      .with_padding(Padding::all(pixels(20)))
      .with_gap(pixels(12))
      .with_debug_name("form_screen");
  auto root = imm::div(ctx, ep_pair, panel);
  Entity &entity = root.ent();

  imm::label(ctx, mk(entity, 0), screen.title,
             ComponentConfig{}
                 .with_size(ComponentSize{percent(1.f), pixels(40)})
                 .with_font_size(28.f)
                 .with_debug_name("form_screen_title"));
  auto body = imm::div(ctx, mk(entity, 1),
                       ComponentConfig{}
                           .with_size(ComponentSize{percent(1.f), expand(1.f)})
                           .with_flex_direction(FlexDirection::Column)
                           .with_overflow(Overflow::Scroll, Axis::Y)
                           .with_scrollbar_gutter(true)
                           .with_padding(Padding::Right(pixels(8)))
                           .with_debug_name("form_screen_body"));
  ScreenResult result;
  result.body = &body.ent();
  result.changed = fields(ctx, body.ent(), table);

  auto footer = imm::hstack(ctx, mk(entity, 2),
                            ComponentConfig{}
                                .with_size(ComponentSize{percent(1.f),
                                                         pixels(48)})
                                .with_gap(pixels(12))
                                .with_debug_name("form_screen_footer"));
  int slot = 0;
  auto action = [&](const std::string &label, const char *name) {
    if (label.empty())
      return false;
    return static_cast<bool>(imm::button(
        ctx, mk(footer.ent(), slot++),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(128), pixels(42)})
            .with_label(label)
            .with_debug_name(name)));
  };
  result.back = action(screen.back_label, "form_screen_back");
  result.reset = action(screen.reset_label, "form_screen_reset");
  result.save = action(screen.save_label, "form_screen_save");
  return result;
}

// A vector as rows. The row function gets a Row to put cells in and the item;
// identity follows the caller's key through an ImmScope, so a player leaving
// the middle of a lobby does not hand their widget state to the next player.
//
//   form::rows(ctx, mk(root), players,
//              [](const Player &p) { return p.id; },
//              [](auto &row, Player &p) {
//                row.text(p.name);
//                row.muted(p.ready ? "ready" : "waiting");
//              });
template <typename Ctx> struct Row {
  Ctx &ctx;
  Entity &entity;
  int cell = 0;

  void text(const std::string &s, ComponentConfig config = ComponentConfig{}) {
    if (config.size.is_default)
      config.with_size(ComponentSize{expand(1.f), percent(1.f)});
    imm::label(ctx, mk(entity, cell++), s, config);
  }
  void muted(const std::string &s,
             ComponentConfig config = ComponentConfig{}) {
    if (config.size.is_default)
      config.with_size(ComponentSize{children(), percent(1.f)});
    imm::label_muted(ctx, mk(entity, cell++), s, config);
  }
  bool button(const std::string &s,
              ComponentConfig config = ComponentConfig{}) {
    if (config.size.is_default)
      config.with_size(ComponentSize{children(), pixels(30)});
    return static_cast<bool>(
        imm::button(ctx, mk(entity, cell++), config.with_label(s)));
  }
};

template <typename Items, typename KeyFn, typename RowFn>
ElementResult rows(HasUIContext auto &ctx, EntityParent ep_pair, Items &items,
                   KeyFn &&key_of, RowFn &&row_fn,
                   ComponentConfig config = ComponentConfig(),
                   float row_height = 40.f) {
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.f), children()});
  config.with_flex_direction(FlexDirection::Column)
      .with_debug_name("form_rows");
  auto container = imm::div(ctx, ep_pair, config);
  for (auto &item : items) {
    ImmScope scope(static_cast<EntityID>(key_of(item)));
    auto row = imm::hstack(
        ctx, mk(container.ent(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{percent(1.f), pixels(row_height)})
            .with_gap(pixels(12))
            .with_debug_name("form_row"));
    Row<std::decay_t<decltype(ctx)>> cells{ctx, row.ent(), 0};
    row_fn(cells, item);
  }
  return container;
}

// The migration bridge: one imm screen inside a rectangle a legacy layout
// already carved. A game with its own rect-based UI moves screen by screen
// instead of in one rewrite; the screen inside neither knows nor cares.
template <typename Fn>
ElementResult in_rect(HasUIContext auto &ctx, EntityParent ep_pair,
                      RectangleType rect, Fn &&fn) {
  auto host = imm::div(ctx, ep_pair,
                       ComponentConfig{}
                           .with_absolute_position(rect.x, rect.y)
                           .with_size(ComponentSize{pixels(rect.width),
                                                    pixels(rect.height)})
                           .with_flex_direction(FlexDirection::Column)
                           .with_debug_name("form_in_rect"));
  fn(host.ent());
  return host;
}

} // namespace afterhours::ui::form
