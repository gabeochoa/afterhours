#pragma once

// Hover text. Nothing in the library offered it, so every consumer that wanted
// a tooltip hand-rolled a popover and positioned it themselves.
//
// Placement goes through overlay::place, the same flipping and clamping a
// dropdown uses, so a tooltip on an element near an edge turns to the other
// side instead of going off screen.

#include <optional>
#include <string>

#include "../../developer.h"
#include "../animation/store.h"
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

  HasTooltip() = default;
  HasTooltip(std::string t, float d, overlay::Placement p,
             std::optional<Size> fs = std::nullopt, float pad = 8.f,
             float g = 4.f)
      : text(std::move(t)), delay(d), placement(p), font_size(fs),
        padding(pad), gap(g) {}
};

// Opt-in tooltip motion, and it's global because the tooltip is: one shows
// at a time, and the warm window is a fact about the last one rather than
// about any element. The first tooltip waits out its delay and fades in;
// a neighbour reached inside the warm window shows at once, which is what
// makes sweeping a toolbar readable instead of a series of fresh waits.
struct TooltipMotion {
  float enter_seconds = 0.15f;
  float warm_seconds = 0.5f; // the usual delay, reused
  float from_scale = 0.96f;
};
inline std::optional<TooltipMotion> &tooltip_motion() {
  static std::optional<TooltipMotion> value;
  return value;
}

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

  motion::Track<float> presence;
  float warm_left = 0.f;

  bool is_showing() const { return showing != -1 && !text.empty(); }
  float presence_value() const {
    return presence.started() ? std::clamp(presence.value(), 0.f, 1.f) : 1.f;
  }
};

template <typename InputAction>
struct UpdateTooltips : System<UIContext<InputAction>> {
  virtual void for_each_with(Entity &, UIContext<InputAction> &context,
                             float dt) override {
    auto *state = EntityHelper::get_singleton_cmp<TooltipState>();
    if (state == nullptr)
      return;
    const auto cfg = tooltip_motion();
    if (cfg) {
      const float step = motion::scaled_dt(dt);
      state->presence.advance(step);
      state->warm_left = std::max(0.f, state->warm_left - step);
      dt = step;
    }
    const bool was_showing = state->is_showing();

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
          anchor = detail::on_screen_bounds(e, e.get<UIComponent>().rect());
          text = e.get<HasTooltip>().text;
          delay = e.get<HasTooltip>().delay;
          placement = e.get<HasTooltip>().placement;
          font_size = e.get<HasTooltip>().font_size;
          padding = e.get<HasTooltip>().padding;
          gap = e.get<HasTooltip>().gap;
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
      if (cfg && was_showing) state->warm_left = cfg->warm_seconds;
      // Field by field: BaseComponent is not assignable.
      state->hovered = -1;
      state->elapsed = 0.f;
      state->showing = -1;
      state->text.clear();
      return;
    }

    // Moving to a different element restarts the wait rather than inheriting
    // the last one's, so dragging across a toolbar does not pop every button.
    // With motion on, a tooltip that was actually up leaves the toolbar
    // warm: the user has already said they want to read these, so the next
    // one inside the window shows immediately and without a fade. Hovering
    // something that never showed earns no such credit.
    const bool warm = cfg && (was_showing || state->warm_left > 0.f);
    if (state->hovered != owner) {
      state->hovered = owner;
      state->elapsed = 0.f;
      state->showing = -1;
      state->text.clear();
      if (from_focus || warm) {
        state->presence.from(1.f);
        state->warm_left = cfg ? cfg->warm_seconds : 0.f;
      } else {
        return;
      }
    } else {
      const bool already = state->is_showing();
      state->elapsed += dt;
      if (!from_focus && state->elapsed < delay && !already)
        return;
      if (cfg && !already && !from_focus) {
        state->presence.reduced_fade(true);
        if (motion::is_instant()) {
          state->presence.from(1.f);
        } else {
          const float seconds = motion::is_reduced()
                                    ? std::min(cfg->enter_seconds, 0.15f)
                                    : cfg->enter_seconds;
          state->presence.from(0.f).to(
              1.f, motion::ease(std::max(seconds, 0.f),
                                motion::ease_out_strong()));
        }
      } else if (from_focus && !already) {
        state->presence.from(1.f);
      }
    }

    state->showing = owner;
    state->anchor = anchor;
    state->text = text;
    state->placement = placement;
    state->font_size = font_size;
    state->padding = padding;
    state->gap = gap;
  }
};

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
        context.theme.text_scale, context.screen_height,
        context.screen_width);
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

    // Presence grows the box out of its anchor and fades it. Padding, type
    // and line height scale with it, or the words would sit still inside a
    // box that's moving.
    const float presence = tooltip_motion() ? state->presence_value() : 1.f;
    const float grow = (!tooltip_motion() || motion::is_reduced())
                           ? 1.f
                           : 1.f - (1.f - presence) *
                                       (1.f - tooltip_motion()->from_scale);
    const auto clamp01 = [](float v) { return std::clamp(v, 0.f, 1.f); };
    const float ax = w > 0.f ? clamp01((state->anchor.x + state->anchor.width / 2.f - placed.x) / w) : .5f;
    const float ay = h > 0.f ? clamp01((state->anchor.y + state->anchor.height / 2.f - placed.y) / h) : .5f;
    using P = overlay::Placement;
    const float ox = placed.used == P::Right ? 0.f : placed.used == P::Left ? 1.f : ax;
    const float oy = placed.used == P::Below ? 0.f : placed.used == P::Above ? 1.f : ay;
    const RectangleType box{placed.x + w * ox * (1.f - grow),
                            placed.y + h * oy * (1.f - grow), w * grow,
                            h * grow};
    const float pad = padding * grow;
    const auto faded = [presence](Color c) {
      c.a = static_cast<unsigned char>(std::clamp(float(c.a) * presence, 0.f, 255.f));
      return c;
    };
    const float roundness = resolve_roundness(context.theme.corner_radius,
                                             context.theme.roundness, box);
    const auto background = context.theme.raised_surface();
    if (context.theme.corner_curve == CornerCurve::Continuous) {
      const CornerShape shape{
          CornerRadii::all(std::clamp(roundness, 0.f, 1.f) *
                           std::min(box.width, box.height) * .5f)
              .masked(context.theme.rounded_corners),
          context.theme.corner_curve};
      draw_rectangle_corners(box, shape, context.theme.segments, faded(background));
      draw_rectangle_corners_lines(box, shape, context.theme.segments,
                                   faded(context.theme.subtle_border()));
    } else {
      draw_rectangle_rounded(box, roundness, context.theme.segments, faded(background),
                             context.theme.rounded_corners);
      draw_rectangle_rounded_lines(box, roundness, context.theme.segments,
          faded(context.theme.subtle_border()), context.theme.rounded_corners);
    }
    begin_scissor_mode(static_cast<int>(box.x + pad),
                       static_cast<int>(box.y + pad),
                       static_cast<int>(std::max(0.f, box.width - pad * 2.f)),
                       static_cast<int>(std::max(0.f, box.height - pad * 2.f)));
    float y = box.y + pad;
    const auto foreground = faded(colors::auto_text_color(
        background, context.theme.font, context.theme.darkfont));
    for (const auto &line : lines) {
      draw_text_ex(font, line.c_str(), Vector2Type{box.x + pad, y},
                   font_size * grow, 1.f, foreground);
      y += line_height * grow;
    }
    end_scissor_mode();
  }
};

} // namespace ui
} // namespace afterhours
