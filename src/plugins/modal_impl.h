#pragma once

// The modal panel and the dialog presets built on it. Included by modal.h
// in header-only mode, and by src/lib/ui_modal.cpp in compiled mode. See
// docs/compiled_mode.md.
//
// Everything here takes UIContextCore: a modal reads focus, theme,
// scaling and the input gate, and none of those is the host's action
// enum. Escape and the backdrop are the systems' business and stay typed
// in the header, as does the prompt's text field, which arrives as one
// function pointer the way the colour editor's hex field does.

#include "modal.h"

namespace afterhours {

// Internal implementation for creating a modal
AH_DEF ui::imm::ElementResult modal::detail::modal_impl(
    ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair,
    bool &open, ModalConfig config) {
    using namespace ui;
    using namespace ui::imm;

    auto [entity, parent] = deref(ep_pair);

    // Initialize Modal component if needed
    Modal &m = entity.template addComponentIfMissing<Modal>();

    // Check if a system requested this modal to close
    if (m.pending_close) {
        if (!m.exiting()) m.result = m.pending_close_result;
        m.pending_close = false;
        m.pending_close_result = DialogResult::Pending;
        open = false;  // This modifies the user's bool reference
    }

    // Handle state transitions
    bool was_open = m.was_open_last_frame;
    bool is_open = open;
    const Modal::Phase phase_before = m.phase;
    auto &presence = entity.template addComponentIfMissing<motion::HasTracks>()
                         .template track<float>(kPresenceTrack);

    const auto finish_close = [&] {
        auto &root = get_modal_root();
        auto it = std::find(root.modal_stack.begin(),
                            root.modal_stack.end(), entity.id);
        if (it != root.modal_stack.end()) {
            root.modal_stack.erase(it);
        }
        if (ctx.focus_id == ctx.ROOT || is_entity_in_tree(entity.id, ctx.focus_id))
            ctx.restore_focus(m.previously_focused_element);
        m.phase = Modal::Phase::Hidden;
    };

    if (is_open && !was_open) {
        if (m.exiting()) {
            presence.to(1.f, config.enter_motion.value_or(motion::Spring::smooth()));
        } else {
            m.open_with(config, ctx.capture_focus());
            auto &root = get_modal_root();
            m.open_order = root.modal_sequence++;
            root.modal_stack.push_back(entity.id);
            if (config.enter_motion.has_value() && !motion::is_instant())
                presence.from(0.f).to(1.f, *config.enter_motion);
            else
                presence.from(1.f);
        }
        m.phase = Modal::Phase::Entering;
    } else if (!is_open && was_open) {
        if (m.exit_motion.has_value() && !motion::is_instant()) {
            m.phase = Modal::Phase::Exiting;
            presence.to(0.f, *m.exit_motion);
        } else {
            finish_close();
        }
    }
    if (m.phase == Modal::Phase::Entering && !presence.active())
        m.phase = Modal::Phase::Visible;
    if (m.exiting() && !presence.active())
        finish_close();

    m.was_open_last_frame = is_open;
    if (is_open != was_open || m.phase != phase_before) sync_input(ctx);

    // Always get/create the backdrop entity so we can manage its
    // visibility
    EntityID backdrop_id = entity.id + 1000000;
    auto &overlay_root = layout_root(parent);
    auto backdrop_ep = mk(overlay_root, backdrop_id);
    auto [backdrop_entity, backdrop_parent] = deref(backdrop_ep);

    if (!m.presenting()) {
        entity.template toggleComponent<ShouldHide>(true);
        backdrop_entity.template toggleComponent<ShouldHide>(true);
        return {false, entity};
    }
    const float presence_value = presence.started() ? presence.value() : 1.f;

    entity.template toggleComponent<ShouldHide>(false);
    backdrop_entity.template toggleComponent<ShouldHide>(false);

    // Layer this modal by its depth in the stack so nested modals (and
    // their backdrops) render above the modal beneath them instead of
    // colliding at the same layer. Children inherit max(child, parent)
    // layer, so bumping the modal/backdrop lifts their content too.
    // Content helpers read m.render_layer (set here) for the exact
    // layer to sit just above this modal's panel.
    config.render_layer =
        render_layer_for_depth(entity.id, config.render_layer);
    m.render_layer = config.render_layer;

    // Get screen dimensions for centering
    auto *res = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>();
    int screen_w = res ? res->current_resolution.width : 1280;
    int screen_h = res ? res->current_resolution.height : 720;

    const auto chrome_size = [&](float value) {
        const float scale = ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode) == ScalingMode::Adaptive
            ? 1.f : static_cast<float>(screen_h) / 720.f;
        return pixels(value * scale);
    };
    float width_px = resolve_size(config.width, screen_w, screen_h);
    float height_px = resolve_size(config.height, screen_w, screen_h);

    // Anchor the modal: pin the main axis to the chosen edge, center
    // the cross axis. Sizing to the full cross axis yields drawers
    // (Left/Right) and bottom/top sheets & banners.
    float sw = static_cast<float>(screen_w);
    float sh = static_cast<float>(screen_h);
    const bool adaptive =
        ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode) ==
        ScalingMode::Adaptive;
    const float pos_scale =
        adaptive && ctx.theme.ui_scale > 0.f ? ctx.theme.ui_scale : 1.f;
    float cx = (sw / pos_scale - width_px) / 2.0f;
    float cy = (sh / pos_scale - height_px) / 2.0f;
    float x_pos = cx, y_pos = cy;
    switch (config.anchor) {
    case ModalAnchor::Center: break;
    case ModalAnchor::Top: y_pos = 0.f; break;
    case ModalAnchor::Bottom: y_pos = sh / pos_scale - height_px; break;
    case ModalAnchor::Left: x_pos = 0.f; break;
    case ModalAnchor::Right: x_pos = sw / pos_scale - width_px; break;
    }

    // Create the full-screen backdrop at the layout root. Its layer
    // ensures it renders before the modal and blocks input. We use a div (not button) to avoid hover state
    // color changes. Visual backdrop (div) - this provides the dimmed
    // background appearance
    auto backdrop_visual =
        div(ctx, backdrop_ep,
            ComponentConfig{}
                .with_size(
                    ComponentSize{pixels(static_cast<float>(screen_w)),
                                  pixels(static_cast<float>(screen_h))})
                .with_absolute_position()
                .with_corner_radius(0.f)
                .with_custom_background(config.backdrop_color)
                .with_render_layer(config.render_layer - 1)
                .with_debug_name("modal_backdrop"));
    backdrop_visual.cmp().computed_rel[Axis::X] = 0;
    backdrop_visual.cmp().computed_rel[Axis::Y] = 0;
    backdrop_entity.template addComponentIfMissing<HasOpacity>().value *= presence_value;

    // Note: Backdrop clicks for light dismiss are handled by
    // ModalCloseWatcherSystem which checks if clicks are outside the
    // modal and sets pending_close. We check pending_close at the start
    // of this function.

    // Create modal container. Use with_absolute_position(x, y) so the
    // centered position is stored as absolute_pos_x/y and survives the
    // autolayout pass (poking computed_rel directly would be overwritten
    // by compute_relative_positions).
    auto panel_config = config.panel.value_or(
        ComponentConfig{}
            .with_size(ComponentSize{pixels(width_px), pixels(height_px)})
            .with_absolute_position(x_pos, y_pos)
            .with_flex_direction(FlexDirection::Column)
            .with_no_wrap()
            .with_background(Theme::Usage::Surface)
            .with_corner_radius(ctx.theme.panel_corner_radius)
            .with_border(ctx.theme.subtle_border(), 1.f)
            .with_padding(Padding::all(chrome_size(24)))
            .with_debug_name("modal"));
    panel_config.with_render_layer(config.render_layer);
    init_component(ctx, EntityParent{entity, config.panel ? parent : overlay_root},
                   panel_config, ComponentType::Div);
    entity.template addComponentIfMissing<HasOpacity>().value *= presence_value;

    // Add title if specified
    if (!config.title.empty()) {
        auto header = div(
            ctx, mk(entity, 0),
            ComponentConfig{}
                .with_size(ComponentSize{percent(1.0f), chrome_size(36)})
                .with_flex_direction(FlexDirection::Row)
                .with_justify_content(JustifyContent::SpaceBetween)
                .with_align_items(AlignItems::Center)
                // Title belongs with its message, not floating between
                // it and the panel edge.
                .with_margin(Margin{.bottom = chrome_size(8)})
                .with_render_layer(config.render_layer)
                .with_debug_name("modal_header"));

        div(ctx, mk(header.ent(), 0),
            ComponentConfig{}
                .with_label(config.title)
                .with_size(ComponentSize{expand(), percent(1.0f)})
                // Was the body's own 18px, so the title did not read
                // as one. One step up the scale from the body.
                .with_font_size(chrome_size(TypographyScale::BASE_SIZE_720P * TypographyScale::RATIO))
                .with_font_weight(colors::FontWeight::Bold)
                .with_auto_text_color(true)
                .with_render_layer(config.render_layer)
                .with_debug_name("modal_title"));

        if (config.show_close_button) {
            if (button(ctx, mk(header.ent(), 1),
                       ComponentConfig{}
                           .with_label("X")
                           .with_size(ComponentSize{chrome_size(36), chrome_size(36)})
                           .with_padding(Padding::all(pixels(0)))
                           .with_custom_background(colors::transparent())
                           .with_custom_text_color(colors::auto_text_color(
                               ctx.theme.surface, ctx.theme.font, ctx.theme.darkfont))
                           .with_corner_radius(ctx.theme.corner_radius.value_or(8.f))
                           .with_render_layer(config.render_layer)
                           .with_debug_name("modal_close"))) {
                m.result = DialogResult::Dismissed;
                open = false;
            }
        }
    }

    // Note: the modal is already queued for render by init_component
    // (via apply_render_layer) in correct document order — before its
    // children — so header/content at the same layer render above the
    // panel. No explicit re-queue (which would draw the panel over its
    // own children) and no per-child layer offset are needed.

    return {true, entity};
}


// Wrapping, comfortably-padded message body. Uses a fixed height (not
// expand()) so it never eats the button row's space (expand is greedy
// and would overlap a fixed-height sibling). Explicit font size is
// required for wrapping.
//
// Font uses h720 like every box in this file. Mixing an h720 box with a
// fixed-pixel font means the box shrinks below 720p while the text does
// not, and the content overflows the dialog.
AH_DEF void modal::detail::dialog_message(ui::UIContextCore &ctx,
                           ui::imm::EntityParent ep_pair,
                           const std::string &message,
                           int content_layer) {
    using namespace ui;
    using namespace ui::imm;
    div(ctx, ep_pair,
        ComponentConfig{}
            .with_label(message)
            .with_size(ComponentSize{percent(1.0f), h720(96)})
            .with_padding(Spacing::sm)
            .with_font_size(TypographyScale::base())
            .with_text_overflow(TextOverflow::Wrap)
            .with_render_layer(content_layer)
            .with_debug_name("dialog_message"));
}

// Right-aligned action row (STYLE_GUIDE §3: actions trail, right-aligned).
AH_DEF ui::imm::ElementResult modal::detail::dialog_button_row(
    ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair,
    int content_layer) {
    using namespace ui;
    using namespace ui::imm;
    return div(ctx, ep_pair,
               ComponentConfig{}
                   .with_size(ComponentSize{percent(1.0f), h720(56)})
                   .with_flex_direction(FlexDirection::Row)
                   .with_justify_content(JustifyContent::FlexEnd)
                   .with_align_items(AlignItems::Center)
                   .with_flex_wrap(FlexWrap::NoWrap)
                   .with_padding(Padding{.right = DefaultSpacing::medium()})
                   .with_render_layer(content_layer)
                   .with_debug_name("dialog_buttons"));
}

// One dialog action button: fixed width (children()+padding renders
// wider than its allocated box and escapes the row), 44px tall hit
// target, centered label, leading gap so buttons never touch, colored by
// emphasis. Returns true on click.
AH_DEF bool modal::detail::dialog_button(ui::UIContextCore &ctx,
                          ui::imm::EntityParent ep_pair,
                          const std::string &label, DialogButton kind,
                          int content_layer) {
    using namespace ui;
    using namespace ui::imm;
    auto cfg =
        ComponentConfig{}
            .with_label(label)
            .with_size(ComponentSize{w1280(130), h720(44)})
            .with_font_size(h720(16.0f))
            .with_alignment(TextAlignment::Center)
            .with_margin(Margin{.left = DefaultSpacing::medium()})
            .with_render_layer(content_layer);
    if (kind == DialogButton::Primary)
        cfg.with_background(Theme::Usage::Primary);
    else if (kind == DialogButton::Danger)
        cfg.with_background(Theme::Usage::Error);
    else if (kind == DialogButton::Tertiary)
        // Ghost, so it reads as the quieter third option.
        cfg.with_custom_background(colors::transparent());
    else
        cfg.with_custom_background(ctx.theme.raised_surface())
            .with_border(ctx.theme.control_border(ctx.theme.raised_surface()), 1.f);
    return button(ctx, ep_pair, cfg);
}

// Content-layer readback: children must draw above the (depth-adjusted)
// modal panel or they render behind it.
AH_DEF int modal::detail::content_layer_of(ui::imm::ElementResult &result) {
    if (result.ent().template has<Modal>())
        return result.ent().template get<Modal>().render_layer;
    return static_cast<int>(RenderLayer::Modal);
}

// Helper to create info dialog content
AH_DEF ui::imm::ElementResult modal::detail::create_info_content(
    ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair,
    bool &open, const std::string &title, const std::string &message,
    const std::string &button_label) {
    using namespace ui;
    using namespace ui::imm;

    auto result = modal_impl(ctx, ep_pair, open,
                             ModalConfig{}
                                 .with_size(h720(420), h720(280))
                                 .with_title(title)
                                 .with_show_close_button(false));

    if (result) {
        int content_layer = content_layer_of(result);
        dialog_message(ctx, mk(result.ent(), 0), message, content_layer);
        auto button_row =
            dialog_button_row(ctx, mk(result.ent(), 1), content_layer);
        if (dialog_button(ctx, mk(button_row.ent(), 0), button_label,
                          DialogButton::Primary, content_layer)) {
            open = false;
        }
    }

    return result;
}

// Helper to create confirm dialog content.
// danger=true styles the confirm action as destructive (Error color);
// the safe action (Cancel) sits leftmost so it's the calm default.
AH_DEF modal::ModalResult modal::detail::create_confirm_content(
    ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair,
    bool &open, const std::string &title, const std::string &message,
    const std::string &confirm_label, const std::string &cancel_label,
    bool danger) {
    using namespace ui;
    using namespace ui::imm;

    DialogResult dialog_result = DialogResult::Pending;

    auto result = modal_impl(ctx, ep_pair, open,
                             ModalConfig{}
                                 .with_size(h720(540), h720(280))
                                 .with_title(title)
                                 .with_show_close_button(false));

    if (result) {
        int content_layer = content_layer_of(result);
        dialog_message(ctx, mk(result.ent(), 0), message, content_layer);
        auto row =
            dialog_button_row(ctx, mk(result.ent(), 1), content_layer);

        // Cancel first (leftmost of the right-aligned cluster) = calm
        // default; confirm/destructive action trails on the right.
        if (dialog_button(ctx, mk(row.ent(), 0), cancel_label,
                          DialogButton::Neutral, content_layer)) {
            dialog_result = DialogResult::Cancelled;
            open = false;
        }
        if (dialog_button(ctx, mk(row.ent(), 1), confirm_label,
                          danger ? DialogButton::Danger
                                 : DialogButton::Primary,
                          content_layer)) {
            dialog_result = DialogResult::Confirmed;
            open = false;
        }
    }

    // Check if modal was closed by escape/backdrop
    if (!open && result.ent().template has<Modal>()) {
        Modal &m = result.ent().template get<Modal>();
        if (m.result != DialogResult::Pending) {
            dialog_result = m.result;
        }
    }

    return {result, dialog_result};
}

// Helper to create fyi dialog content
AH_DEF modal::ModalResult modal::detail::create_fyi_content(
    ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair,
    bool &open, const std::string &title, const std::string &message,
    const std::string &primary_label, const std::string &dismiss_label,
    const std::string &tertiary_label) {
    using namespace ui;
    using namespace ui::imm;

    DialogResult dialog_result = DialogResult::Pending;

    auto result = modal_impl(ctx, ep_pair, open,
                             ModalConfig{}
                                 .with_size(h720(640), h720(280))
                                 .with_title(title)
                                 .with_show_close_button(false));

    if (result) {
        int content_layer = content_layer_of(result);
        dialog_message(ctx, mk(result.ent(), 0), message, content_layer);
        auto row =
            dialog_button_row(ctx, mk(result.ent(), 1), content_layer);

        // Left-to-right: tertiary (if any), dismiss, primary (emphasis,
        // rightmost).
        if (!tertiary_label.empty()) {
            if (dialog_button(ctx, mk(row.ent(), 0), tertiary_label,
                              DialogButton::Tertiary, content_layer)) {
                dialog_result = DialogResult::Custom;
                open = false;
            }
        }
        if (dialog_button(ctx, mk(row.ent(), 1), dismiss_label,
                          DialogButton::Neutral, content_layer)) {
            dialog_result = DialogResult::Cancelled;
            open = false;
        }
        if (dialog_button(ctx, mk(row.ent(), 2), primary_label,
                          DialogButton::Primary, content_layer)) {
            dialog_result = DialogResult::Confirmed;
            open = false;
        }
    }

    // Check if modal was closed by escape/backdrop
    if (!open && result.ent().template has<Modal>()) {
        Modal &m = result.ent().template get<Modal>();
        if (m.result != DialogResult::Pending) {
            dialog_result = m.result;
        }
    }

    return {result, dialog_result};
}

// Helper to create prompt (text input) dialog content.
// On OK, `value` holds the entered text and result is Confirmed.
AH_DEF modal::ModalResult modal::detail::create_prompt_content(
    ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair,
    bool &open, std::string &value, const std::string &title,
    const std::string &message, const std::string &ok_label,
    const std::string &cancel_label, PromptField field) {
    using namespace ui;
    using namespace ui::imm;

    DialogResult dialog_result = DialogResult::Pending;

    auto result = modal_impl(ctx, ep_pair, open,
                             ModalConfig{}
                                 .with_size(h720(540), h720(300))
                                 .with_title(title)
                                 .with_show_close_button(false));

    if (result) {
        int content_layer = content_layer_of(result);

        // Prompt message: fixed height so the field + buttons fit.
        div(ctx, mk(result.ent(), 0),
            ComponentConfig{}
                .with_label(message)
                .with_size(ComponentSize{percent(1.0f), h720(56)})
                .with_padding(Spacing::md)
                .with_font_size(h720(18.0f))
                .with_text_overflow(TextOverflow::Wrap)
                .with_render_layer(content_layer));

        field.build(
            mk(result.ent(), 1), value,
            ComponentConfig{}
                // expand(), not percent: percent ignores the margins
                // and the field ran past the dialog's right edge.
                .with_size(ComponentSize{expand(), h720(40)})
                .with_margin(
                    Margin{.left = DefaultSpacing::medium(),
                           .right = DefaultSpacing::medium()})
                .with_background(Theme::Usage::Background)
                .with_rounded_corners(RoundedCorners().all_round())
                .with_corner_radius(ctx.theme.corner_radius.value_or(8.f))
                .with_escape_blurs(false)
                .with_render_layer(content_layer));

        auto row =
            dialog_button_row(ctx, mk(result.ent(), 2), content_layer);
        if (dialog_button(ctx, mk(row.ent(), 0), cancel_label,
                          DialogButton::Neutral, content_layer)) {
            dialog_result = DialogResult::Cancelled;
            open = false;
        }
        if (dialog_button(ctx, mk(row.ent(), 1), ok_label,
                          DialogButton::Primary, content_layer)) {
            dialog_result = DialogResult::Confirmed;
            open = false;
        }
    }

    if (!open && result.ent().template has<Modal>()) {
        Modal &m = result.ent().template get<Modal>();
        if (m.result != DialogResult::Pending) {
            dialog_result = m.result;
        }
    }

    return {result, dialog_result};
}

}  // namespace afterhours
