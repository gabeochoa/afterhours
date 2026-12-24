#pragma once

// Hover text. Nothing in the library offered it, so every consumer that wanted
// a tooltip hand-rolled a popover and positioned it themselves.
//
// Placement goes through overlay::place, the same flipping and clamping a
// dropdown uses, so a tooltip on an element near an edge turns to the other
// side instead of going off screen.

#include <bitset>
#include <cmath>
#include <optional>
#include <string>

#include "../../developer.h"
#include "components.h"
#include "context.h"
#include "overlay.h"
#include "styling_defaults.h"
#include "text_selection.h"

namespace afterhours {
namespace ui {

struct HasTooltip : BaseComponent {
  std::string text;
  // Hovering is not asking. A tooltip that appears the instant the cursor
  // crosses something flashes at anyone moving across the screen.
  float delay = 0.5f;
  overlay::Placement placement = overlay::Placement::Below;
  std::optional<Size> font_size;
  float padding = 8.f;
  float gap = 4.f;
  std::optional<TooltipStyle> style;

  HasTooltip() = default;
  HasTooltip(std::string t, float d, overlay::Placement p,
             std::optional<Size> fs = std::nullopt, float pad = 8.f,
             float g = 4.f, std::optional<TooltipStyle> s = std::nullopt)
      : text(std::move(t)), delay(d), placement(p), font_size(fs),
        padding(pad), gap(g), style(s) {}
};

// Which tooltip is up, and how long its element has been hovered. Singleton:
// only one shows at a time, because the cursor is only in one place.
struct TooltipState : BaseComponent {
  EntityID hovered = -1;
  float elapsed = 0.f;
  // Set once the delay is met; what the renderer looks for.
  EntityID showing = -1;
  RectangleType anchor{};
  std::string text;
  overlay::Placement placement = overlay::Placement::Below;
  std::optional<Size> font_size;
  float padding = 8.f;
  float gap = 4.f;
  std::optional<TooltipStyle> style;

  bool is_showing() const { return showing != -1 && !text.empty(); }
};

template <typename InputAction>
struct UpdateTooltips : System<UIContext<InputAction>> {
  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float dt) override {
    auto *state = EntityHelper::get_singleton_cmp<TooltipState>();
    if (state == nullptr)
      return;

    // is often a child that has none, so walk up: hovering a button's label
    // should still count as hovering the button.
    EntityID owner = -1;
    RectangleType anchor{};
    std::string text;
    float delay = 0.5f;
    auto placement = overlay::Placement::Below;
    std::optional<Size> font_size;
    float padding = 8.f;
    float gap = 4.f;
    std::optional<TooltipStyle> style;

    auto find_owner = [&](EntityID start) {
      for (int id = start; id >= 0;) {
        OptEntity oe = UICollectionHolder::getEntityForID(id);
        if (!oe.valid())
          break;
        Entity &e = oe.asE();
        if (e.has<HasTooltip>() && e.has<UIComponent>() &&
            !(e.has<HasLabel>() &&
              !e.get<HasLabel>().label.empty() &&
              e.get<HasTooltip>().text == e.get<HasLabel>().label &&
              !e.get<HasLabel>().truncated)) {
          owner = id;
          anchor = e.get<UIComponent>().rect();
          text = e.get<HasTooltip>().text;
          delay = e.get<HasTooltip>().delay;
          placement = e.get<HasTooltip>().placement;
          font_size = e.get<HasTooltip>().font_size;
          padding = e.get<HasTooltip>().padding;
          gap = e.get<HasTooltip>().gap;
          style = e.get<HasTooltip>().style;
          return;
        }
        if (!e.has<UIComponent>())
          break;
        id = e.get<UIComponent>().parent;
      }
    };

    find_owner(context.hot_id);
    const bool from_focus = owner == -1 && context.focus_visible() &&
                            context.has_interacted;
    if (from_focus)
      find_owner(context.focus_id);

    if (owner == -1) {
      // Field by field: BaseComponent is not assignable.
      state->hovered = -1;
      state->elapsed = 0.f;
      state->showing = -1;
      state->text.clear();
      return;
    }

    // Moving to a different element restarts the wait rather than inheriting
    // the last one's, so dragging across a toolbar does not pop every button.
    if (state->hovered != owner) {
      state->hovered = owner;
      state->elapsed = 0.f;
      state->showing = -1;
      state->text.clear();
      if (!from_focus)
        return;
    } else {
      state->elapsed += dt;
      if (!from_focus && state->elapsed < delay)
        return;
    }

    state->showing = owner;
    state->anchor = anchor;
    state->text = text;
    state->placement = placement;
    state->font_size = font_size;
    state->padding = padding;
    state->gap = gap;
    state->style = style;
  }
};

namespace detail {

// One tooltip's paint, with every question answered. Split out of the
// renderer because the precedence is the part worth reading: the widget's
// field, then the theme's, then what tooltips have always done.
struct ResolvedTooltipStyle {
  Color background;
  Color foreground;
  Color border;
  float roundness;
  std::bitset<4> corners;
};

inline ResolvedTooltipStyle
resolve_tooltip_style(const Theme &theme,
                      const std::optional<TooltipStyle> &widget,
                      const RectangleType &box) {
  const TooltipStyle own = widget.value_or(TooltipStyle{});
  const TooltipStyle &themed = theme.tooltip_style;

  const Color background = own.background.value_or(
      themed.background.value_or(theme.raised_surface()));
  // Against the background that actually got picked. A pale-yellow tooltip
  // under a dark theme needs dark text even when nobody named a foreground.
  const Color foreground = own.foreground.value_or(themed.foreground.value_or(
      colors::auto_text_color(background, theme.font, theme.darkfont)));
  const Color border =
      own.border.value_or(themed.border.value_or(theme.subtle_border()));

  const std::optional<float> radius =
      own.corner_radius.has_value() ? own.corner_radius : themed.corner_radius;
  if (!radius.has_value()) {
    // Nobody asked, so the theme's own radius, fraction and mask all stand.
    return {background, foreground, border,
            resolve_roundness(theme.corner_radius, theme.roundness, box),
            theme.rounded_corners};
  }
  // A stray non-finite radius is square rather than geometry no backend
  // can draw; resolve_roundness already clamps the rest to a pill.
  const float px = std::isfinite(*radius) ? std::max(0.f, *radius) : 0.f;
  return {background, foreground, border,
          resolve_roundness(px, 0.f, box), std::bitset<4>().set()};
}

} // namespace detail

// Drawn last and outside the layout tree, so it sits over whatever it
// describes rather than being clipped by it.
template <typename InputAction>
struct RenderTooltip : System<UIContext<InputAction>> {
  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float) override {
    const auto *state = EntityHelper::get_singleton_cmp<TooltipState>();
    if (state == nullptr || !state->is_showing())
      return;

    auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
    if (fonts == nullptr || context.screen_width <= 0 || context.screen_height <= 0)
      return;

    const auto &defaults = imm::UIStylingDefaults::get();
    const auto font = fonts->get_font(defaults.resolved_font_name());
    const auto mode = context.scaling_mode.value_or(defaults.scaling_mode);
    const float font_size = resolve_font_size(
        state->font_size.value_or(defaults.default_font_size),
        context.screen_height, mode, context.theme.ui_scale,
        context.theme.text_scale);
    if (font_size <= 0.f)
      return;

    const float scale = mode == ScalingMode::Adaptive
                            ? context.theme.ui_scale
                            : context.screen_height / 720.f;
    const float padding = state->padding * scale;
    const float max_width = std::min(360.f * scale,
                                    context.screen_width - padding * 2.f);
    if (max_width <= padding * 2.f)
      return;

    const auto measure = [&](const std::string &text) {
      return measure_text(font, text.c_str(), font_size, 1.f).x;
    };
    const auto lines = detail::wrap_text_to_width(
        state->text, max_width - padding * 2.f, measure);
    float width = 0.f;
    for (const auto &line : lines)
      width = std::max(width, measure(line));
    const float line_height = std::max(font_size,
        measure_text(font, "Ag", font_size, 1.f).y) * 1.5f;
    const float w = std::min(max_width, width + padding * 2.f);
    const float h = std::min(context.screen_height,
        line_height * static_cast<float>(lines.size()) + padding * 2.f);
    const auto placed = overlay::place(state->anchor, w, h,
        context.screen_width, context.screen_height, state->placement, state->gap * scale);

    const RectangleType box{placed.x, placed.y, w, h};
    const auto paint =
        detail::resolve_tooltip_style(context.theme, state->style, box);
    draw_rectangle_rounded(box, paint.roundness, context.theme.segments,
                           paint.background, paint.corners);
    draw_rectangle_rounded_lines(box, paint.roundness, context.theme.segments,
                                 paint.border, paint.corners);
    begin_scissor_mode(static_cast<int>(box.x + padding),
                       static_cast<int>(box.y + padding),
                       static_cast<int>(std::max(0.f, w - padding * 2.f)),
                       static_cast<int>(std::max(0.f, h - padding * 2.f)));
    float y = box.y + padding;
    for (const auto &line : lines) {
      draw_text_ex(font, line.c_str(), Vector2Type{box.x + padding, y},
                   font_size, 1.f, paint.foreground);
      y += line_height;
    }
    end_scissor_mode();
  }
};

} // namespace ui
} // namespace afterhours
