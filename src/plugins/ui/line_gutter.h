#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../../logging.h"
#include "component_init.h"
#include "element_result.h"
#include "entity_management.h"
#include "imm_components.h"
#include "measure_config.h"
#include "text_measure.h"

namespace afterhours {

namespace ui {

namespace imm {

/// render(slot, line) should ignore pointer events, so the slot keeps the click.
struct GutterColumn {
  std::string name;
  // pixels() units; zero on a numbers column measures the widest number.
  float width = 18.f;
  std::function<void(Entity &slot, size_t line)> render = nullptr;
  bool clickable = true;
  bool line_numbers = false;

  static GutterColumn numbers(float width = 0.f) {
    return {.name = "line_numbers", .width = width, .line_numbers = true};
  }
};

struct LineGutterConfig {
  size_t line_count = 0;
  float line_height = 20.f;
  // Resolved pixels, like HasScrollView::scroll_offset; scroll_source wins.
  float scroll_offset = 0.f;
  // The rendered offset is read, not the easing target.
  const Entity *scroll_source = nullptr;
  size_t first_line_number = 1;
  std::optional<size_t> current_line; // zero-based
  // Empty means just the numbers; otherwise the columns run in order.
  std::vector<GutterColumn> columns;
  float column_gap = 2.f;
  float horizontal_padding = 6.f;
  size_t min_digits = 1;
};

struct GutterClick {
  size_t line = 0;
  size_t column = 0;
  std::string column_name;
};

/// Truthy on a click; [first_line, last_line) is what was built.
struct LineGutterResult {
  ElementResult element;
  std::optional<GutterClick> click;
  size_t first_line = 0;
  size_t last_line = 0;
  float width = 0.f;

  operator bool() const { return click.has_value(); }
  Entity &ent() const { return element.ent(); }
};

namespace detail {

// Pinned size, then the parent's room, then last frame, as in virtual_list.
inline float gutter_viewport_height(const ComponentConfig &config,
                                    const Entity &entity,
                                    const Entity &parent, ScalingMode mode,
                                    float ui_scale) {
  const float screen_h = measure_screen_dim(Axis::Y);
  float parent_h = 0.f, parent_padding = 0.f;
  if (parent.template has<UIComponent>()) {
    const auto &parent_cmp = parent.template get<UIComponent>();
    parent_h = std::max(0.f, parent_cmp.computed[Axis::Y]);
    parent_padding = parent_cmp.computed_padd[Axis::Y];
    const auto &desired = parent_cmp.desired[Axis::Y];
    if (desired.dim == Dim::Pixels || desired.dim == Dim::ScreenPercent)
      parent_h = resolve_to_pixels(desired, screen_h,
                                   parent_cmp.resolved_scaling_mode, ui_scale);
  }
  const float available = std::max(0.f, parent_h - parent_padding);
  const Size &height = config.size.y_axis;
  if (height.dim == Dim::Pixels || height.dim == Dim::ScreenPercent)
    return resolve_to_pixels(height, screen_h, mode, ui_scale);
  if (height.dim == Dim::Percent && available > 0.f)
    return height.value * available;
  if (entity.template has<UIComponent>()) {
    const float last = entity.template get<UIComponent>().rect().height;
    if (last > 0.f)
      return last;
  }
  if (available > 0.f)
    return available;
  return measure_config(config, 0.f, available).size.y;
}

} // namespace detail

/// Slots touching the viewport, clipped at both edges; overscroll stays.
LineGutterResult line_gutter(HasUIContext auto &ctx, EntityParent ep_pair,
                             const LineGutterConfig &gutter_config,
                             ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  const ScalingMode mode = config.scaling_mode.value_or(
      UIStylingDefaults::get().scaling_mode);
  const float scale = mode == ScalingMode::Adaptive ? ctx.theme.ui_scale : 1.f;
  // Resolved pixels below, since the scroll offset already is.
  const auto unscaled = [scale](float resolved) {
    return scale > 0.f ? resolved / scale : resolved;
  };

  const std::vector<GutterColumn> fallback{GutterColumn::numbers()};
  const auto &columns =
      gutter_config.columns.empty() ? fallback : gutter_config.columns;

  const float font_px = resolve_font_size(
      config.font_size, detail::measure_screen_dim(Axis::Y), mode,
      ctx.theme.ui_scale, ctx.theme.text_scale);
  const size_t largest =
      gutter_config.first_line_number +
      (gutter_config.line_count ? gutter_config.line_count - 1 : 0);
  const size_t digits =
      std::max(gutter_config.min_digits, std::to_string(largest).size());
  float numbers_width = 0.f;
  // Widest digit repeated: "1000" isn't the widest four-digit label.
  for (char digit = '0'; digit <= '9'; digit++)
    numbers_width = std::max(
        numbers_width,
        ui::measure_text_line(std::string(digits, digit), config.font_name,
                              font_px, 1.f + config.letter_spacing.value_or(0.f),
                              config.text_effects())
            .x);

  std::vector<float> column_widths;
  std::vector<float> column_x;
  float x = gutter_config.horizontal_padding * scale;
  for (size_t i = 0; i < columns.size(); i++) {
    const float width = columns[i].line_numbers && columns[i].width <= 0.f
                            ? numbers_width
                            : std::max(0.f, columns[i].width * scale);
    column_widths.push_back(width);
    column_x.push_back(x);
    x += width;
    if (i + 1 < columns.size())
      x += gutter_config.column_gap * scale;
  }
  const float total_width = x + gutter_config.horizontal_padding * scale;

  if (config.size.is_default)
    config.with_size(
        ComponentSize{pixels(unscaled(total_width)), percent(1.f)});
  if (config.color_usage == Theme::Usage::Default &&
      !config.custom_color.has_value())
    config.with_background(Theme::Usage::Surface);
  if (!config.has_border())
    config.with_border_right(ctx.theme.subtle_border(), pixels(1.f));
  if (config.debug_name.empty())
    config.with_debug_name("line_gutter");
  if (!config.corner_radius.has_value() && !config.roundness.has_value())
    config.disable_rounded_corners();
  config.with_overflow(Overflow::Hidden).with_skip_tabbing(true);
  const float viewport =
      detail::gutter_viewport_height(config, entity, parent, mode,
                                     ctx.theme.ui_scale);
  init_component(ctx, ep_pair, config, ComponentType::Div, false,
                 "line_gutter");

  LineGutterResult result{ElementResult{false, entity}, std::nullopt, 0, 0,
                          total_width};
  const float line_height = gutter_config.line_height * scale;
  if (line_height <= 0.f || gutter_config.line_count == 0 || viewport <= 0.f) {
    if (line_height <= 0.f) {
      static std::atomic_bool logged = false;
      if (!logged.exchange(true))
        log_error("line_gutter: line_height must be positive; building an "
                  "empty gutter");
    }
    return result;
  }

  // No HasScrollView yet is the normal first frame; the fallback stands in.
  float scroll = gutter_config.scroll_offset;
  if (gutter_config.scroll_source &&
      gutter_config.scroll_source->template has<HasScrollView>())
    scroll = gutter_config.scroll_source->template get<HasScrollView>()
                 .scroll_offset.y;

  // Lines whose box touches [scroll, scroll + viewport).
  const long count = static_cast<long>(gutter_config.line_count);
  const long first = std::clamp(
      static_cast<long>(std::floor(scroll / line_height)), 0L, count);
  const long last = std::clamp(
      static_cast<long>(std::ceil((scroll + viewport) / line_height)), 0L,
      count);
  result.first_line = static_cast<size_t>(first);
  result.last_line = static_cast<size_t>(std::max(first, last));
  if (result.last_line == result.first_line)
    return result;

  const size_t visible = result.last_line - result.first_line;
  // A rounded-up recycle pool, as in virtual_list.
  constexpr size_t BLOCK = 32;
  const size_t capacity = ((visible + 4 + BLOCK - 1) / BLOCK) * BLOCK;

  const Color muted =
      config.custom_text_color.value_or(ctx.theme.font_muted);
  const Color current_text = config.custom_text_color.value_or(ctx.theme.font);
  const Color current_wash =
      colors::mix(ctx.theme.surface, ctx.theme.accent, 0.28f);

  const auto clear_pointer = [&](EntityID id) {
    if (ctx.is_active(id))
      ctx.set_active(ctx.ROOT);
    if (ctx.is_hot(id))
      ctx.set_hot(ctx.ROOT);
  };
  for (size_t line = result.first_line; line < result.last_line; line++) {
    bool now_a_different_line = false;
    const bool current = gutter_config.current_line == line;
    auto row = div(
        ctx,
        mk_keyed(entity, static_cast<EntityID>(line % capacity), line + 1,
                 &now_a_different_line),
        ComponentConfig::inherit_from(config, "gutter_row")
            .without_border()
            .disable_rounded_corners()
            .with_size(ComponentSize{percent(1.f),
                                     pixels(gutter_config.line_height)})
            .with_scaling_mode(mode)
            .with_absolute_position(
                0.f, unscaled(static_cast<float>(line) * line_height - scroll))
            .with_custom_background(current ? current_wash
                                            : colors::transparent())
            .with_skip_grid_snap()
            .with_skip_tabbing(true)
            .with_ignore_pointer_events()
            .with_debug_name(fmt::format("gutter_row_{}", line)));
    if (now_a_different_line)
      clear_pointer(row.ent().id);

    for (size_t i = 0; i < columns.size(); i++) {
      const GutterColumn &column = columns[i];
      auto slot_config =
          ComponentConfig::inherit_from(config, "gutter_slot")
              .without_border()
              .disable_rounded_corners()
              .with_size(ComponentSize{pixels(unscaled(column_widths[i])),
                                       pixels(gutter_config.line_height)})
              .with_scaling_mode(mode)
              .with_absolute_position(unscaled(column_x[i]), 0.f)
              .with_transparent_bg()
              .with_skip_grid_snap()
              .with_skip_tabbing(true)
              .with_debug_name(
                  fmt::format("gutter_{}_{}", column.name, line));
      if (column.line_numbers)
        slot_config
            .with_label(std::to_string(gutter_config.first_line_number + line))
            .with_alignment(TextAlignment::Right)
            .with_text_inset(0.f, 0.f)
            .with_custom_text_color(current ? current_text : muted)
            .with_auto_text_color(false);
      if (column.clickable && !config.disabled)
        slot_config.with_accessible(
            AccessibleRole::Button,
            fmt::format("{} line {}", column.name,
                        gutter_config.first_line_number + line));
      auto slot = div(ctx, mk(row.ent(), static_cast<int>(i)), slot_config);

      // Drop presses recorded while this slot showed another line.
      if (column.clickable && !config.disabled) {
        auto &listener =
            slot.ent().template addComponentIfMissing<HasClickListener>(
                [](Entity &) {});
        if (now_a_different_line) {
          listener.down = false;
          clear_pointer(slot.ent().id);
        } else if (listener.down && !result.click) {
          result.click = GutterClick{line, i, column.name};
        }
      } else {
        slot.ent().template removeComponentIfExists<HasClickListener>();
      }
      if (column.render)
        column.render(slot.ent(), line);
    }
  }

  return result;
}

}

}

}
