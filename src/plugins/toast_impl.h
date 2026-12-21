#pragma once

// Toast creation and layout. Included by toast.h in header-only mode,
// and by src/lib/ui_toast.cpp in compiled mode. A toast reads theme,
// scaling, the pointer and the render queue, none of which is the host's
// action enum; the layout system stays typed only to find the context.

#include "toast.h"

namespace afterhours {

AH_DEF ui::imm::ElementResult toast::detail::create_simple_toast(
    ui::UIContextCore &ctx, const std::string &msg,
    Level level, float duration,
    Color custom_color) {
    // Set the label with icon and message (no prefix for info/success).
    std::string icon = icon_for_level(level);
    const std::string label =
        icon.empty() ? msg : icon + " " + msg;

    for (Entity &entity : EntityQuery({.force_merge = true})
                              .whereHasComponent<Toast>()
                              .gen()) {
        Toast &existing = entity.get<Toast>();
        if (!entity.cleanup && !existing.is_expired() &&
            existing.level == level && existing.message == label &&
            (level != Level::Custom ||
             (existing.custom_color.r == custom_color.r && existing.custom_color.g == custom_color.g &&
              existing.custom_color.b == custom_color.b && existing.custom_color.a == custom_color.a))) {
            existing.elapsed = 0.f;
            existing.duration = duration;
            return {true, entity};
        }
    }

    ui::imm::ElementResult result =
        schedule(ctx, level, duration, custom_color);
    result.ent().get<ui::HasLabel>().label = label;
    result.ent().get<Toast>().message = label;
    return result;
}

AH_DEF ui::imm::ElementResult toast::schedule(
    ui::UIContextCore &ctx, Level level,
    float duration, Color custom_color) {
    using namespace ui;

    {
        RefEntities live = EntityQuery()
                               .whereHasComponent<Toast>()
                               .whereLambda([](const Entity &e) {
                                   return !e.cleanup &&
                                          !e.get<Toast>().is_expired();
                               })
                               .gen();
        std::sort(live.begin(), live.end(),
                  [](Entity &a, Entity &b) {
                      return a.get<Toast>().elapsed >
                             b.get<Toast>().elapsed;
                  });
        while (static_cast<int>(live.size()) >= MAX_VISIBLE) {
            live.front().get().cleanup = true;
            live.erase(live.begin());
        }
    }

    // Create independent entity (not through IMM mk())
    Entity &entity = EntityHelper::createEntity();

    // Determine background color
    Color bg_color = [&]() {
        if (level == Level::Custom) {
            return custom_color;
        }
        switch (level) {
            case Level::Success:
                return ctx.theme.success;
            case Level::Warning:
                return ctx.theme.warning;
            case Level::Error:
                return ctx.theme.error;
            case Level::Custom:
            case Level::Info:
            default:
                return ctx.theme.primary;
        }
    }();

    // Add UI component manually (not through IMM)
    entity.addComponent<UIComponent>(entity.id);
    auto &ui = entity.get<UIComponent>();
    ui.make_absolute();
    ui.set_desired_width(WIDTH).set_desired_height(HEIGHT);
    ui.flex_direction = FlexDirection::Row;
    const auto &defaults = imm::UIStylingDefaults::get();
    const auto &font_name = defaults.resolved_font_name();
    ui.enable_font(font_name, defaults.default_font_size, true);
    ui.resolved_scaling_mode = ctx.scaling_mode.value_or(defaults.scaling_mode);

    // Get screen resolution to resolve sizes
    auto *res = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>();
    if (res) {
        int screen_w = res->current_resolution.width;
        int screen_h = res->current_resolution.height;
        ui.computed[Axis::X] = resolve_size(WIDTH, screen_w, screen_h);
        ui.computed[Axis::Y] = resolve_size(HEIGHT, screen_w, screen_h);
    }

    entity.addComponent<HasColor>(bg_color);
    entity.addComponent<ui::HasOpacity>(1.0f);
    entity.addComponent<ui::HasRoundedCorners>()
        .set(ctx.theme.rounded_corners)
        .set_roundness(ctx.theme.roundness)
        .set_radius_px(ctx.theme.corner_radius);
    entity.addComponent<Toast>(Toast(level, duration, bg_color));
    auto &label = entity.addComponent<ui::HasLabel>("");
    label.text_overflow = ui::TextOverflow::Wrap;
    label.text_inset = Vector2Type{12.f, 8.f};
    label.explicit_text_color =
        colors::auto_text_color(bg_color, ctx.theme.font, ctx.theme.darkfont);
    entity.addComponent<ui::UIComponentDebug>("toast");

    // Note: Don't queue for render here - ToastLayoutSystem handles
    // rendering after positioning to avoid flash at (0,0)

    // Toast is visible when not expired
    Toast &t = entity.get<Toast>();
    bool is_visible = !t.is_expired();

    return {is_visible, entity};
}

AH_DEF void toast::detail::layout_toasts(ui::UIContextCore *ctx_ptr) {
auto *res = EntityHelper::get_singleton_cmp<
    window_manager::ProvidesCurrentResolution>();
if (!res) return;

int screen_w = res->current_resolution.width;
int screen_h = res->current_resolution.height;

// Resolve sizes for current resolution
float width_px = resolve_size(WIDTH, screen_w, screen_h);
float height_px = resolve_size(HEIGHT, screen_w, screen_h);
float padding_px = resolve_size(PADDING, screen_w, screen_h);
float gap_px = resolve_size(TOAST_GAP, screen_w, screen_h);
float y_offset = 0.f;
int index = 0;

for (Entity &entity : EntityQuery()
                          .whereHasComponent<Toast>()
                          .whereHasComponent<ui::UIComponent>()
                          .gen()) {
    Toast &t = entity.get<Toast>();
    ui::UIComponent &ui = entity.get<ui::UIComponent>();

    if (ui.desired[ui::Axis::X].dim != ui::Dim::None)
        ui.computed[ui::Axis::X] = resolve_size(ui.desired[ui::Axis::X], screen_w, screen_h);
    else if (ui.computed[ui::Axis::X] <= 0)
        ui.computed[ui::Axis::X] = width_px;
    float base_height = height_px;
    if (ui.desired[ui::Axis::Y].dim != ui::Dim::None)
        base_height = resolve_size(ui.desired[ui::Axis::Y], screen_w, screen_h);

    float toast_height = base_height;
    if (entity.has<ui::HasLabel>()) {
        const auto &label = entity.get<ui::HasLabel>();
        const Vector2Type inset =
            label.text_inset.value_or(Vector2Type{12.f, 8.f});
        toast_height = detail::wrapped_height(
            label.label, ui.computed[ui::Axis::X], base_height,
            ui.resolved_font_name(),
            resolve_size(ui.font_size, screen_w, screen_h),
            inset.x, inset.y);
        toast_height = std::min(
            toast_height,
            std::max(base_height,
                     static_cast<float>(screen_h) - 2.f * padding_px));
    }
    ui.computed[ui::Axis::Y] = toast_height;
    float y_pos = static_cast<float>(screen_h) - padding_px -
                  toast_height - y_offset;
    const bool at_top = position == Position::TopLeft || position == Position::TopRight;
    if (at_top) y_pos = padding_px + y_offset;
    const float toast_width = ui.computed[ui::Axis::X];
    float x_pos = (static_cast<float>(screen_w) - toast_width) / 2.0f;
    if (position == Position::TopLeft || position == Position::BottomLeft)
        x_pos = padding_px;
    if (position == Position::TopRight || position == Position::BottomRight)
        x_pos = static_cast<float>(screen_w) - padding_px - toast_width;

    const bool instant = motion::is_instant();
    float alpha_ease = instant ? 1.0f : detail::ease_out_expo(t.progress());
    float slide_offset = instant ? 0.0f : (1.0f - alpha_ease) * 24.0f;
    y_pos += at_top ? -slide_offset : slide_offset;

    ui.computed_rel[ui::Axis::X] = x_pos;
    ui.computed_rel[ui::Axis::Y] = y_pos;
    if (!t.is_expired()) y_offset += toast_height + gap_px;

    if (entity.has<ui::HasOpacity>()) {
        entity.get<ui::HasOpacity>().value = alpha_ease;
    }

    t.hovered = false;
    if (ctx_ptr) {
        const RectangleType rect{x_pos, y_pos, toast_width,
                                 toast_height};
        t.hovered = ui::is_mouse_inside(ctx_ptr->mouse.pos, rect);
        if (t.hovered && ctx_ptr->mouse.just_pressed) t.dismiss();
    }

    if (!t.is_expired() && !entity.cleanup) {
        if (ctx_ptr) {
            ctx_ptr->queue_render(ui::RenderInfo{entity.id, 100});
        }
        index++;
    }
}
        }


}  // namespace afterhours
