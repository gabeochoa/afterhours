#pragma once

#include <cmath>
#include <concepts>
#include <string>
#include <vector>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/entity_query.h"
#include "../core/system.h"
#include "../developer.h"
#include "../drawing_helpers.h"
#include "animation.h"
#include "color.h"
#include "ui/element_result.h"
#include "ui/imm_components.h"
#include "ui/menu.h"
#include "ui/rendering.h"
#include "ui/text_input/text_input.h"
#include "ui/systems.h"
#include "ui/theme.h"
#include "window_manager.h"

namespace afterhours {

// Concept for InputAction enum types
template<typename T>
concept InputActionLike = std::is_enum_v<T>;

// Dialog result enum
enum class DialogResult {
    Pending,    // Dialog still open
    Confirmed,  // OK/Yes/Confirm clicked
    Cancelled,  // Cancel/No clicked or Escape pressed
    Dismissed,  // Backdrop clicked or X button
    Custom,     // Custom button clicked (for tertiary actions)
};

// ClosedBy modes (following HTML dialog spec)
enum class ClosedBy {
    Any,           // Close on escape OR click outside (light dismiss)
    CloseRequest,  // Close on escape only (default for modal)
    None           // Manual close only
};

// Forward declaration
struct modal;

// Where the modal is anchored on screen. The main axis is pinned to the
// chosen edge; the cross axis is centered. Size the modal to fill the cross
// axis for edge-anchored patterns (e.g. Right + full-height = side drawer,
// Bottom + full-width = bottom sheet / banner).
enum struct ModalAnchor { Center, Top, Bottom, Left, Right };

// Render layers. Modals sit well above base UI. Header/content are children
// of the modal, so they render above the panel at the same layer via document
// pre-order (no per-child offset needed).
enum struct RenderLayer : int {
    Base = 0,
    Modal = 1000,
};

// Layers between stacked modals: each nested modal is bumped by this so it
// (and its backdrop, one layer below) clears the modal beneath it. It is a
// spacing value, not a layer of its own.
constexpr int MODAL_LAYER_STRIDE = 10;

constexpr size_t PRESENCE_TRACK = 900;
constexpr size_t BACKDROP_TRACK = 901;
constexpr size_t PUSH_BACK_TRACK = 902;
constexpr size_t DRAG_TRACK = 903;

// Opt-in overlay motion, on top of the presence track with_motion() already
// had. Existing callers keep the plain fade, and each piece can be turned
// off on its own because a drawer and a settings dialog don't want the same
// set. The numbers a source stated are the defaults (.96 push-back); the
// rest reuse durations already in the library or plain fields here, rather
// than hiding in the implementation.
struct ModalMotion {
    bool transform = true;       // centre scales, edges slide from their edge
    bool fast_backdrop_exit = true;
    bool backdrop_handover = true; // one dim across stacked/swapped modals
    bool push_back = true;         // covered modals recede
    bool drag_to_close = false;    // a gesture shouldn't appear unasked
    float center_from_scale = 0.96f;
    float push_back_scale = 0.96f;
    float push_back_opacity = 0.75f;
    float backdrop_exit_seconds = 0.15f;
    float drag_threshold = 0.35f;  // fraction of the panel's travel
    float drag_velocity_px_s = 600.f;
};

// Modal configuration. `panel` replaces the panel outright (the caller then
// owns its size and position); `panel_overrides`, `header_config` and
// `title_config` merge over the defaults the modal builds, so centring and
// the stack's render layer stay the library's. DialogConfig below is the
// convenience-dialog spelling of the same parts.
struct ModalConfig {
    ui::Size width = ui::h720(400);
    ui::Size height = ui::h720(200);
    std::string title;
    ModalAnchor anchor = ModalAnchor::Center;
    std::optional<ui::imm::ComponentConfig> panel;
    std::optional<ui::imm::ComponentConfig> panel_overrides;
    std::optional<ui::imm::ComponentConfig> header_config;
    std::optional<ui::imm::ComponentConfig> title_config;
    // Face for the modal and everything built inside it that names none of
    // its own. Sizes stay each widget's, because a font name is not a
    // request to resize the header or flatten a type scale.
    std::optional<std::string> font_name;
    // Two stacked modals otherwise both own "modal_title".
    std::string debug_name_prefix;
    ClosedBy closed_by = ClosedBy::CloseRequest;
    bool show_close_button = true;
    Color backdrop_color = {0, 0, 0, 128};
    int render_layer = static_cast<int>(RenderLayer::Modal);
    std::optional<motion::Mode> enter_motion;
    std::optional<motion::Mode> exit_motion;
    std::optional<ModalMotion> overlay_motion;

    // Turns the lot on, supplying enter/exit modes by anchor if the caller
    // hasn't: a drawer gets the drawer curve, a centred dialog doesn't.
    ModalConfig &with_overlay_motion(ModalMotion value = ModalMotion{}) {
        overlay_motion = value;
        return *this;
    }

    ModalConfig &with_motion(motion::Mode enter, motion::Mode exit) {
        enter_motion = std::move(enter);
        exit_motion = std::move(exit);
        return *this;
    }

    ModalConfig &with_size(ui::Size w, ui::Size h) {
        width = w;
        height = h;
        return *this;
    }

    ModalConfig &with_panel(ui::imm::ComponentConfig value) {
        panel = std::move(value);
        return *this;
    }

    ModalConfig &with_panel_overrides(ui::imm::ComponentConfig value) {
        panel_overrides = std::move(value);
        return *this;
    }

    ModalConfig &with_header_config(ui::imm::ComponentConfig value) {
        header_config = std::move(value);
        return *this;
    }

    ModalConfig &with_title_config(ui::imm::ComponentConfig value) {
        title_config = std::move(value);
        return *this;
    }

    ModalConfig &with_font(const std::string &name) {
        font_name = name;
        return *this;
    }

    ModalConfig &with_debug_name_prefix(const std::string &prefix) {
        debug_name_prefix = prefix;
        return *this;
    }
    std::string part_name(std::string_view part) const {
        return ui::imm::debug_part_name(debug_name_prefix, part);
    }

    ModalConfig &with_title(const std::string &t) {
        title = t;
        return *this;
    }

    ModalConfig &with_closed_by(ClosedBy cb) {
        closed_by = cb;
        return *this;
    }

    ModalConfig &with_show_close_button(bool show) {
        show_close_button = show;
        return *this;
    }

    ModalConfig &with_backdrop_color(Color c) {
        backdrop_color = c;
        return *this;
    }

    ModalConfig &with_render_layer(int layer) {
        render_layer = layer;
        return *this;
    }

    ModalConfig &with_anchor(ModalAnchor a) {
        anchor = a;
        return *this;
    }
};

// Presentation for the convenience dialogs (confirm, confirm_danger, fyi,
// info, prompt), so a screen no longer walks the returned descendants and
// restyles them by internal name and order.
//
// Omitting it, or passing DialogConfig{}, builds exactly what the dialogs
// built before it existed: each preset keeps its own default size, and every
// field here is an absence until the caller names it.
//
// The parts are the semantic pieces a dialog is made of, not a mirror of
// today's entity tree. A part config merges over that part's defaults with
// ComponentConfig::apply_overrides_from, the same door setting_row and
// prompt_bar use, so it only has to say what changes. The library re-pins
// what it owns afterwards: the label text, the debug name, the render layer
// the modal stack assigned, and -- for the panel -- the size and anchored
// position with_size asked for. Everything else about how a part looks is
// the caller's, including hiding it or disabling an action.
//
// Precedence, where two spellings can name the same thing: with_padding and
// with_border win over the panel config, with_actions_justify and
// with_action_gap win over the action configs, and a part's own font wins
// over with_font. The dialog-level fields exist where an override cannot say
// it at all -- apply_overrides_from reads a zero margin or JustifyContent::
// FlexStart as "unset", so neither a flush button row nor a left-aligned one
// is expressible as a part config alone.
//
// Native modal behaviour is not up for configuration here. The input gate,
// focus trap and restore, Escape handling, backdrop and stacking run exactly
// as they do for a bare modal; closed_by, show_close_button, anchor and the
// backdrop colour are the caller choices ModalConfig already offered and the
// presets used to hardcode.
struct DialogConfig {
    std::optional<ui::Size> width;
    std::optional<ui::Size> height;
    // Face for the title, body, actions and prompt field. Sizes stay each
    // part's own -- naming a font shouldn't flatten the type scale -- so a
    // caller who wants different sizes sets them on the parts.
    std::optional<std::string> font_name;
    std::optional<ui::Padding> padding;
    // An empty Border here is a setting, not an absence: it's how
    // without_border() removes the panel's default edge.
    std::optional<ui::Border> border;
    std::optional<ui::JustifyContent> actions_justify;
    std::optional<ui::Size> action_gap;

    std::optional<ClosedBy> closed_by;
    std::optional<bool> show_close_button;
    std::optional<Color> backdrop_color;
    std::optional<ModalAnchor> anchor;
    std::string debug_name_prefix;
    // The same presence the bare modal offers; a preset isn't a reason to
    // lose the drawer slide or the backdrop handover.
    std::optional<motion::Mode> enter_motion;
    std::optional<motion::Mode> exit_motion;
    std::optional<ModalMotion> overlay_motion;

    // Named parts. `action_config` covers every button; the per-emphasis
    // configs merge over it, so a screen can size all its actions once and
    // still recolour only the destructive one.
    std::optional<ui::imm::ComponentConfig> panel_config;
    std::optional<ui::imm::ComponentConfig> header_config;
    std::optional<ui::imm::ComponentConfig> title_config;
    std::optional<ui::imm::ComponentConfig> body_config;
    std::optional<ui::imm::ComponentConfig> actions_config;
    std::optional<ui::imm::ComponentConfig> action_config;
    std::optional<ui::imm::ComponentConfig> primary_action_config;
    std::optional<ui::imm::ComponentConfig> neutral_action_config;
    std::optional<ui::imm::ComponentConfig> danger_action_config;
    std::optional<ui::imm::ComponentConfig> tertiary_action_config;
    // The prompt's text field. Ignored by the dialogs that don't have one.
    std::optional<ui::imm::ComponentConfig> input_config;
    // Visible lines in the prompt's field. Absent is today's single line;
    // present swaps the field for the real text area, so Enter breaks a line
    // and long text wraps and scrolls instead of sliding sideways.
    std::optional<int> input_lines;

    DialogConfig &with_size(ui::Size w, ui::Size h) {
        width = w;
        height = h;
        return *this;
    }
    DialogConfig &with_width(ui::Size w) {
        width = w;
        return *this;
    }
    DialogConfig &with_height(ui::Size h) {
        height = h;
        return *this;
    }
    DialogConfig &with_font(const std::string &name) {
        font_name = name;
        return *this;
    }
    DialogConfig &with_padding(ui::Padding value) {
        padding = value;
        return *this;
    }
    DialogConfig &with_border(Color color, ui::Size thickness,
                              ui::BorderStyle style = ui::BorderStyle::Solid) {
        border = ui::Border::all(color, thickness, style);
        return *this;
    }
    DialogConfig &with_border(Color color, float thickness = 1.f,
                              ui::BorderStyle style = ui::BorderStyle::Solid) {
        return with_border(color, ui::pixels(thickness), style);
    }
    DialogConfig &without_border() {
        border = ui::Border{};
        return *this;
    }
    DialogConfig &with_actions_justify(ui::JustifyContent value) {
        actions_justify = value;
        return *this;
    }
    DialogConfig &with_action_gap(ui::Size value) {
        action_gap = value;
        return *this;
    }
    DialogConfig &with_closed_by(ClosedBy value) {
        closed_by = value;
        return *this;
    }
    DialogConfig &with_show_close_button(bool show) {
        show_close_button = show;
        return *this;
    }
    DialogConfig &with_backdrop_color(Color value) {
        backdrop_color = value;
        return *this;
    }
    DialogConfig &with_anchor(ModalAnchor value) {
        anchor = value;
        return *this;
    }
    DialogConfig &with_motion(motion::Mode enter, motion::Mode exit) {
        enter_motion = std::move(enter);
        exit_motion = std::move(exit);
        return *this;
    }
    DialogConfig &with_overlay_motion(ModalMotion value = ModalMotion{}) {
        overlay_motion = value;
        return *this;
    }
    DialogConfig &with_debug_name_prefix(const std::string &prefix) {
        debug_name_prefix = prefix;
        return *this;
    }
    std::string part_name(std::string_view part) const {
        return ui::imm::debug_part_name(debug_name_prefix, part);
    }

    DialogConfig &with_panel_config(ui::imm::ComponentConfig value) {
        panel_config = std::move(value);
        return *this;
    }
    DialogConfig &with_header_config(ui::imm::ComponentConfig value) {
        header_config = std::move(value);
        return *this;
    }
    DialogConfig &with_title_config(ui::imm::ComponentConfig value) {
        title_config = std::move(value);
        return *this;
    }
    DialogConfig &with_body_config(ui::imm::ComponentConfig value) {
        body_config = std::move(value);
        return *this;
    }
    DialogConfig &with_actions_config(ui::imm::ComponentConfig value) {
        actions_config = std::move(value);
        return *this;
    }
    DialogConfig &with_action_config(ui::imm::ComponentConfig value) {
        action_config = std::move(value);
        return *this;
    }
    DialogConfig &with_primary_action_config(ui::imm::ComponentConfig value) {
        primary_action_config = std::move(value);
        return *this;
    }
    DialogConfig &with_neutral_action_config(ui::imm::ComponentConfig value) {
        neutral_action_config = std::move(value);
        return *this;
    }
    DialogConfig &with_danger_action_config(ui::imm::ComponentConfig value) {
        danger_action_config = std::move(value);
        return *this;
    }
    DialogConfig &
    with_tertiary_action_config(ui::imm::ComponentConfig value) {
        tertiary_action_config = std::move(value);
        return *this;
    }
    DialogConfig &with_input_config(ui::imm::ComponentConfig value) {
        input_config = std::move(value);
        return *this;
    }
    // A multiline prompt. The field shows this many lines and, unless the
    // caller named a dialog height, the dialog grows by what the extra lines
    // cost, so asking for six lines doesn't mean also doing the arithmetic.
    // Text-area options (max lines, word wrap, submit on enter, line height,
    // placeholder) ride input_config; a size there wins over the line count,
    // and with_single_line there doesn't, because this is the caller saying
    // the field is multiline.
    DialogConfig &with_multiline_input(int lines = 4) {
        input_lines = lines < 1 ? 1 : lines;
        return *this;
    }
};

struct modal : developer::Plugin {
    // Root container for modal stack - singleton
    struct ModalRoot : BaseComponent {
        std::vector<EntityID> modal_stack;  // For z-ordering, newest at back
        size_t modal_sequence = 0;          // For unique ordering
    };

    // Component attached to individual modal entities
    struct Modal : BaseComponent {
        enum struct Phase { Hidden, Entering, Visible, Exiting };
        Phase phase = Phase::Hidden;
        std::optional<motion::Mode> exit_motion;
        bool was_open_last_frame = false;
        DialogResult result = DialogResult::Pending;
        std::string return_value;
        Color backdrop_color = {0, 0, 0, 128};
        ClosedBy closed_by = ClosedBy::CloseRequest;
        bool show_close_button = true;
        size_t open_order = 0;
        ui::FocusReturnToken previously_focused_element;
        int render_layer = static_cast<int>(RenderLayer::Modal);
        std::string title;

        // Flag set by systems to signal the modal should close
        // The modal_impl will check this and set open = false
        bool pending_close = false;
        DialogResult pending_close_result = DialogResult::Pending;
        std::optional<ModalMotion> motion_cfg;
        ModalAnchor anchor = ModalAnchor::Center;
        bool dragging = false;
        bool exit_from_drag = false;
        float drag_start = 0.f; // pointer along the close axis, at the grab
        float drag_last = 0.f;
        float drag_velocity = 0.f;
        EntityID backdrop_entity = -1;

        Modal() = default;

        // Initialize modal state when opening
        void open_with(const ModalConfig &config,
                       ui::FocusReturnToken focus_to_restore) {
            result = DialogResult::Pending;
            backdrop_color = config.backdrop_color;
            closed_by = config.closed_by;
            show_close_button = config.show_close_button;
            render_layer = config.render_layer;
            title = config.title;
            previously_focused_element = std::move(focus_to_restore);
            motion_cfg = config.overlay_motion;
            anchor = config.anchor;
            dragging = false;
            exit_from_drag = false;
            exit_motion = config.exit_motion;
            if (!exit_motion && motion_cfg)
                exit_motion = motion::ease(
                    0.20f, anchor == ModalAnchor::Center
                               ? motion::ease_out_strong()
                               : motion::ease_drawer());
            pending_close = false;
            pending_close_result = DialogResult::Pending;
        }

        bool presenting() const { return phase != Phase::Hidden; }
        bool exiting() const { return phase == Phase::Exiting; }

        // Request the modal to close (used by systems that don't have access to
        // open&)
        void request_close(
            DialogResult close_result = DialogResult::Dismissed) {
            pending_close = true;
            pending_close_result = close_result;
        }
    };

    // Result type for modals that includes DialogResult
    struct ModalResult {
        ui::imm::ElementResult element;
        DialogResult dialog_result = DialogResult::Pending;

        ModalResult(ui::imm::ElementResult el,
                    DialogResult dr = DialogResult::Pending)
            : element(el), dialog_result(dr) {}

        // Convenience accessors
        operator bool() const { return element; }
        Entity &ent() const { return element.ent(); }
        EntityID id() const { return element.id(); }
        ui::UIComponent &cmp() const { return element.cmp(); }

        // Check dialog result
        bool confirmed() const {
            return dialog_result == DialogResult::Confirmed;
        }
        bool cancelled() const {
            return dialog_result == DialogResult::Cancelled;
        }
        bool dismissed() const {
            return dialog_result == DialogResult::Dismissed;
        }
        DialogResult result() const { return dialog_result; }
    };

    struct detail {
        static void init_singleton(Entity &singleton) {
            singleton.addComponent<ModalRoot>();
            EntityHelper::registerSingleton<ModalRoot>(singleton);
        }

        static ModalRoot &get_modal_root() {
            auto *root = EntityHelper::get_singleton_cmp<ModalRoot>();
            if (!root) {
                log_error("ModalRoot singleton not found");
                throw std::runtime_error(
                    "ModalRoot not initialized. Call "
                    "modal::enforce_singletons() first.");
            }
            return *root;
        }

        static bool is_entity_in_tree(EntityID root_id, EntityID search_id) {
            for (int depth = 0; depth < 64 && search_id != -1; ++depth) {
                if (root_id == search_id) return true;
                auto opt = ui::UICollectionHolder::getEntityForID(search_id);
                if (!opt.valid() || !opt->has<ui::UIComponent>()) return false;
                search_id = opt->get<ui::UIComponent>().parent;
            }
            return false;
        }

        static Entity &layout_root(Entity &parent) {
            Entity *root = &parent;
            for (int depth = 0; depth < 64; ++depth) {
                if (root->has<ui::AutoLayoutRoot>() || !root->has<ui::UIComponent>()) break;
                auto next = ui::UICollectionHolder::getEntityForID(root->get<ui::UIComponent>().parent);
                if (!next.valid()) break;
                root = &next.asE();
            }
            return *root;
        }

        static bool focus_in_temporary_layer(auto &ctx) {
            for (EntityID cur = ctx.focus_id, depth = 0;
                 depth < 64 && cur >= 0 && cur != ctx.ROOT; ++depth) {
                auto opt = ui::UICollectionHolder::getEntityForID(cur);
                if (!opt.valid()) return false;
                Entity &e = opt.asE();
                if (e.get_or_default(&ui::imm::HasMenuState::was_open_last_frame,
                                     false))
                    return true;
                if (e.get_or_default(&ui::HasDropdownState::was_open_last_frame,
                                     false))
                    return true;
                if (e.get_or_default(&text_input::HasTextInputState::escape_blurs,
                                     false))
                    return true;
                if (!e.template has<ui::UIComponent>()) return false;
                cur = e.template get<ui::UIComponent>().parent;
            }
            return false;
        }

        // The topmost modal that isn't leaving. An exiting modal used to
        // hold the gate for its whole exit, blocking the UI underneath and
        // itself at once; the user had already dismissed it, so clicks
        // belong to whatever it revealed.
        static EntityID effective_top() {
            const auto &stack = get_modal_root().modal_stack;
            for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
                auto opt = ui::UICollectionHolder::getEntityForID(*it);
                if (!opt.valid() || !opt->template has<Modal>()) continue;
                if (!opt->template get<Modal>().exiting()) return *it;
            }
            return -1;
        }

        static float track_value(Entity &e, size_t key, float fallback) {
            if (!e.template has<motion::HasTracks>()) return fallback;
            auto &t = e.template get<motion::HasTracks>()
                          .template track<float>(key);
            return t.started() ? t.value() : fallback;
        }
        // Handover group: modals that opted in share one dim. The alpha is
        // the most present member's, which is what holds it steady while
        // one leaves and the next arrives, and the topmost member draws it
        // so it still sits above the panels it covers.
        static float shared_backdrop() {
            float alpha = 0.f;
            for (EntityID id : get_modal_root().modal_stack) {
                auto opt = ui::UICollectionHolder::getEntityForID(id);
                if (!opt.valid() || !opt->template has<Modal>()) continue;
                const auto &cfg = opt->template get<Modal>().motion_cfg;
                if (cfg && cfg->backdrop_handover)
                    alpha = std::max(alpha, track_value(opt.asE(),
                                                        BACKDROP_TRACK, 0.f));
            }
            return std::clamp(alpha, 0.f, 1.f);
        }
        static EntityID backdrop_owner() {
            EntityID owner = -1;
            for (EntityID id : get_modal_root().modal_stack) {
                auto opt = ui::UICollectionHolder::getEntityForID(id);
                if (!opt.valid() || !opt->template has<Modal>()) continue;
                const auto &cfg = opt->template get<Modal>().motion_cfg;
                if (cfg && cfg->backdrop_handover) owner = id;
            }
            return owner;
        }
        // The standard rubber band: travel against the close direction
        // compresses towards the panel's own extent instead of stopping
        // dead or following the hand into the middle of the screen.
        static float rubber_band(float distance, float extent) {
            const float c = 0.55f;
            distance = std::max(distance, 0.f);
            extent = std::max(extent, 1.f);
            return distance * extent * c / (extent + c * distance);
        }

        static void sync_input(ui::imm::HasUIContext auto &ctx) {
            const auto top = effective_top();
            if (top == -1) { ctx.remove_input_gate("modal"); return; }
            ctx.add_input_gate("modal", [top](EntityID id) {
                return id == -1 || is_entity_in_tree(top, id);
            });
            if (!is_entity_in_tree(top, ctx.focus_id)) ctx.focus_id = ctx.ROOT;
            if (!is_entity_in_tree(top, ctx.hot_id)) ctx.hot_id = ctx.ROOT;
            if (!is_entity_in_tree(top, ctx.active_id)) ctx.active_id = ctx.ROOT;
        }

        // Logical pixels: centring below divides the screen by ui_scale and
        // the panel is handed pixels(), so layout owns the zoom.
        static float resolve_size(const ui::Size &size, int screen_w,
                                  int screen_h, ui::ScalingMode mode) {
            if (size.dim == ui::Dim::Percent)
                return size.value * static_cast<float>(screen_w);
            if (!ui::resolves_without_tree(size.dim))
                return size.value;
            // Height as the dimension keeps h720() meaning what it always did
            // here, on both axes.
            return ui::resolve_to_logical_pixels(
                size, static_cast<float>(screen_h), mode,
                static_cast<float>(screen_h), static_cast<float>(screen_w));
        }

        // Render layer for a modal at its current depth in the stack: deeper
        // modals render above shallower ones (and their backdrops/content).
        static int render_layer_for_depth(EntityID id, int base_layer) {
            auto &root = get_modal_root();
            auto it = std::find(root.modal_stack.begin(),
                                root.modal_stack.end(), id);
            int depth = (it == root.modal_stack.end())
                            ? 0
                            : static_cast<int>(
                                  std::distance(root.modal_stack.begin(), it));
            return base_layer + depth * MODAL_LAYER_STRIDE;
        }

        // One named part: the defaults the library builds, the dialog's
        // font, then the caller's config for that part. Labels, debug names
        // and layers are re-pinned by each caller afterwards, because those
        // are the library's -- a part config that renamed the body or lifted
        // a button off the modal's layer would break the inspection and
        // stacking the config exists to stop callers depending on.
        static ui::imm::ComponentConfig part_config(
            ui::imm::ComponentConfig base,
            const std::optional<std::string> &font_name,
            const std::optional<ui::imm::ComponentConfig> &slot) {
            if (font_name) base.font_name = *font_name;
            if (slot) base.apply_overrides_from(*slot);
            return base;
        }

        // Re-pin a part's identity after its config merged. A styled or rich
        // label in the slot goes too: the text is the argument the caller
        // already passed to the dialog, and two sources for it would only
        // disagree.
        static void pin_part(ui::imm::ComponentConfig &cfg,
                             const std::string &label, std::string_view debug_name,
                             int render_layer) {
            cfg.styled_label.clear();
            cfg.with_label(label)
                .with_debug_name(debug_name)
                .with_render_layer(render_layer);
            cfg.render_layer_offset = 0;
        }

        // Internal implementation for creating a modal
        static ui::imm::ElementResult modal_impl(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            bool &open, ModalConfig config) {
            using namespace ui;
            using namespace ui::imm;

            auto [entity, parent] = deref(ep_pair);

            // Initialize Modal component if needed
            Modal &m = entity.template addComponentIfMissing<Modal>();

            // Before any child builds, and withdrawn when the config stops
            // naming a face: custom content is built after this call
            // returns, so the font has to live on the modal rather than in
            // a scope around a body function there isn't one of.
            if (auto *inherited = entity.template toggleComponent<HasInheritedFont>(
                    config.font_name.has_value()))
                inherited->font_name = *config.font_name;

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
            auto &tracks =
                entity.template addComponentIfMissing<motion::HasTracks>();
            auto &presence = tracks.template track<float>(PRESENCE_TRACK);
            auto &backdrop_track = tracks.template track<float>(BACKDROP_TRACK);
            auto &push_track = tracks.template track<float>(PUSH_BACK_TRACK);
            auto &drag_track = tracks.template track<float>(DRAG_TRACK);
            // Reduced motion keeps a 150ms fade whatever mode was asked
            // for, and the transform below simply isn't applied.
            const auto presence_mode = [](motion::Mode mode, bool overlay) {
                if (overlay && motion::is_reduced())
                    return motion::Mode{motion::ease(0.15f,
                                                     motion::ease_out_strong())};
                return mode;
            };
            std::optional<motion::Mode> enter_mode = config.enter_motion;
            if (!enter_mode && config.overlay_motion)
                enter_mode = motion::ease(
                    0.25f, config.anchor == ModalAnchor::Center
                               ? motion::ease_out_strong()
                               : motion::ease_drawer());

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
                presence.cancel();
                backdrop_track.cancel();
                push_track.cancel();
                drag_track.cancel();
            };

            if (is_open && !was_open) {
                if (m.exiting()) {
                    m.exit_from_drag = false;
                    presence.to(1.f, presence_mode(
                        enter_mode.value_or(motion::Spring::smooth()),
                        m.motion_cfg.has_value()));
                    if (m.motion_cfg)
                        backdrop_track.to(1.f, presence_mode(
                            motion::ease(0.20f, motion::ease_out_strong()), true));
                    drag_track.to(0.f, motion::Spring::move());
                } else {
                    // Read the group's dim before joining it: a modal that
                    // replaces another inherits the backdrop where it was
                    // instead of flashing the screen bright and dimming it
                    // again.
                    const float inherited =
                        config.overlay_motion &&
                                config.overlay_motion->backdrop_handover
                            ? shared_backdrop()
                            : 0.f;
                    m.open_with(config, ctx.capture_focus_return());
                    auto &root = get_modal_root();
                    m.open_order = root.modal_sequence++;
                    root.modal_stack.push_back(entity.id);
                    push_track.from(0.f);
                    drag_track.from(0.f);
                    if (enter_mode.has_value() && !motion::is_instant()) {
                        if (m.motion_cfg) presence.reduced_fade(true);
                        presence.from(0.f).to(1.f, presence_mode(
                            *enter_mode, m.motion_cfg.has_value()));
                        backdrop_track.reduced_fade(true);
                        backdrop_track.from(inherited).to(1.f, presence_mode(
                            motion::ease(0.20f, motion::ease_out_strong()),
                            m.motion_cfg.has_value()));
                    } else {
                        presence.from(1.f);
                        backdrop_track.from(1.f);
                    }
                }
                m.phase = Modal::Phase::Entering;
            } else if (!is_open && was_open) {
                if (m.exit_motion.has_value() && !motion::is_instant()) {
                    m.phase = Modal::Phase::Exiting;
                    if (m.motion_cfg) presence.reduced_fade(true);
                    presence.to(0.f, presence_mode(*m.exit_motion,
                                                   m.motion_cfg.has_value()));
                    // The dim doesn't need to outstay the panel it's for.
                    if (m.motion_cfg && m.motion_cfg->fast_backdrop_exit) {
                        backdrop_track.reduced_fade(true);
                        backdrop_track.to(0.f, motion::ease(
                            std::max(m.motion_cfg->backdrop_exit_seconds, 0.f),
                            motion::ease_out_strong()));
                    } else if (m.motion_cfg) {
                        backdrop_track.reduced_fade(true);
                        backdrop_track.to(0.f, presence_mode(*m.exit_motion, true));
                    }
                } else {
                    finish_close();
                }
            }
            if (m.phase == Modal::Phase::Entering && !presence.active())
                m.phase = Modal::Phase::Visible;
            // Below 2% there's nothing to see, but the modal still held the
            // stack, the focus restore and the backdrop while a spring
            // waited out its invisible tail.
            if (m.exiting() &&
                (!presence.active() ||
                 (presence.started() && presence.value() < 0.02f)))
                finish_close();

            if (is_open) ctx.push_dismissal_layer(entity.id, entity.id,
                                         std::remove_cvref_t<decltype(ctx)>::DismissalKind::Modal);
            else ctx.remove_dismissal_layer(entity.id);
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
            const ui::ScalingMode scaling =
                ctx.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode);
            float width_px = resolve_size(config.width, screen_w, screen_h, scaling);
            float height_px = resolve_size(config.height, screen_w, screen_h, scaling);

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

            // Drag to close, along the edge the panel came from (down for a
            // centred one). Only the effective top, only from the panel
            // itself: a press that landed on a button or a field belongs to
            // that control, which hot_id already knows.
            const bool horizontal = config.anchor == ModalAnchor::Left ||
                                    config.anchor == ModalAnchor::Right;
            // A caller-owned panel travels its own size, not the size the
            // default panel would have had. Tree-dependent sizes fall back
            // to last frame's rect, then to the config.
            float panel_w = width_px, panel_h = height_px;
            if (config.panel) {
                if (entity.template has<ui::UIComponent>() &&
                    entity.template get<ui::UIComponent>().rect().width > 0.f) {
                    panel_w = entity.template get<ui::UIComponent>().rect().width;
                    panel_h = entity.template get<ui::UIComponent>().rect().height;
                }
                if (ui::resolves_without_tree(config.panel->size.x_axis.dim))
                    panel_w = resolve_size(config.panel->size.x_axis, screen_w,
                                           screen_h, scaling);
                if (ui::resolves_without_tree(config.panel->size.y_axis.dim))
                    panel_h = resolve_size(config.panel->size.y_axis, screen_w,
                                           screen_h, scaling);
            }
            const float extent = horizontal ? panel_w : panel_h;
            const float close_way =
                (config.anchor == ModalAnchor::Left ||
                 config.anchor == ModalAnchor::Top) ? -1.f : 1.f;
            if (m.motion_cfg && m.motion_cfg->drag_to_close &&
                !m.exiting() && effective_top() == entity.id) {
                const auto &mouse = ctx.mouse;
                const float axis = horizontal ? mouse.pos.x : mouse.pos.y;
                RectangleType panel_rect{x_pos, y_pos, panel_w, panel_h};
                if (entity.template has<ui::UIComponent>() &&
                    entity.template get<ui::UIComponent>().rect().width > 0.f)
                    panel_rect = entity.template get<ui::UIComponent>().rect();
                const bool on_control =
                    ctx.hot_id >= 0 && ctx.hot_id != entity.id &&
                    ctx.hot_id != ctx.ROOT &&
                    is_entity_in_tree(entity.id, ctx.hot_id);
                if (!m.dragging && mouse.just_pressed && !on_control &&
                    ui::is_mouse_inside(mouse.pos, panel_rect)) {
                    m.dragging = true;
                    m.drag_start = axis - close_way * drag_track.value_or(0.f);
                    m.drag_last = axis;
                    m.drag_velocity = 0.f;
                } else if (m.dragging && mouse.left_down) {
                    const float dt = ctx.dt > 0.f ? ctx.dt : 1.f / 60.f;
                    m.drag_velocity = close_way * (axis - m.drag_last) / dt;
                    m.drag_last = axis;
                    drag_track.from(close_way * (axis - m.drag_start));
                }
                if (m.dragging && mouse.just_released) {
                    m.dragging = false;
                    const float off = drag_track.value_or(0.f);
                    if (off >= m.motion_cfg->drag_threshold * extent ||
                        (off > 6.f && m.drag_velocity >=
                                           m.motion_cfg->drag_velocity_px_s)) {
                        // Keep the hand's velocity: the panel leaves at the
                        // speed it was thrown, not at a polite preset.
                        m.exit_from_drag = true;
                        drag_track.to(extent, motion::Spring::drawer(),
                                      m.drag_velocity);
                        m.result = DialogResult::Dismissed;
                        open = false;
                    } else {
                        drag_track.to(0.f, motion::Spring::drawer(),
                                      m.drag_velocity);
                    }
                }
            }

            // A covered modal recedes; the one you can use doesn't.
            if (m.motion_cfg && m.motion_cfg->push_back) {
                const float goal =
                    (!m.exiting() && effective_top() != entity.id) ? 1.f : 0.f;
                if (!push_track.started()) push_track.from(goal);
                else if (std::fabs(push_track.target() - goal) > 0.01f)
                    push_track.to(goal, motion::Spring::move());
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
                        .with_debug_name(config.part_name("modal_backdrop")));
            m.backdrop_entity = backdrop_entity.id;
            backdrop_visual.cmp().computed_rel[Axis::X] = 0;
            backdrop_visual.cmp().computed_rel[Axis::Y] = 0;
            const float backdrop_alpha =
                !m.motion_cfg ? presence_value
                : m.motion_cfg->backdrop_handover
                    ? (backdrop_owner() == entity.id ? shared_backdrop() : 0.f)
                    : std::clamp(backdrop_track.value_or(presence_value), 0.f, 1.f);
            backdrop_entity.template addComponentIfMissing<HasOpacity>().value *= backdrop_alpha;
            // Call order shouldn't matter. A modal emitted before the one
            // that covers it has already drawn its dim this frame, so the
            // last handover member to run puts the whole group right.
            if (m.motion_cfg && m.motion_cfg->backdrop_handover) {
                const EntityID owner = backdrop_owner();
                const float shared = shared_backdrop();
                for (EntityID id : get_modal_root().modal_stack) {
                    auto opt = ui::UICollectionHolder::getEntityForID(id);
                    if (!opt.valid() || !opt->template has<Modal>()) continue;
                    const auto &other = opt->template get<Modal>();
                    if (!other.motion_cfg || !other.motion_cfg->backdrop_handover)
                        continue;
                    auto bd = ui::UICollectionHolder::getEntityForID(
                        other.backdrop_entity);
                    if (bd.valid())
                        bd.asE().template addComponentIfMissing<HasOpacity>()
                            .value = id == owner ? shared : 0.f;
                }
            }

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
                    .with_debug_name(config.part_name("modal")));
            if (config.panel_overrides) {
                panel_config.apply_overrides_from(*config.panel_overrides);
                // Overrides restyle the panel; they don't move it. A caller
                // who wants its own geometry already has with_panel, and a
                // dialog's size belongs to with_size, where the anchoring
                // above can see it.
                if (!config.panel) {
                    panel_config.margin = Margin{};
                    panel_config.absolute_anchor = AbsoluteAnchor::LeadingTop;
                    panel_config
                        .with_size(
                            ComponentSize{pixels(width_px), pixels(height_px)})
                        .with_absolute_position(x_pos, y_pos)
                        .with_flex_direction(FlexDirection::Column)
                        .with_no_wrap();
                    pin_part(panel_config, "", config.part_name("modal"), config.render_layer);
                }
            }
            if (config.font_name &&
                panel_config.font_name == UIComponent::UNSET_FONT)
                panel_config.font_name = *config.font_name;
            if (m.exiting())
                panel_config.with_inert(); // leaving, so not clickable or readable
            panel_config.with_render_layer(config.render_layer);
            panel_config.render_layer_offset = 0;
            init_component(ctx, EntityParent{entity, config.panel ? parent : overlay_root},
                           panel_config, ComponentType::Div);
            const float push = m.motion_cfg && m.motion_cfg->push_back
                                   ? std::clamp(push_track.value_or(0.f), 0.f, 1.f)
                                   : 0.f;
            // An edge panel slides in opaque and lets the backdrop do the
            // fading; fading the drawer too is what makes it look like a
            // ghost of itself halfway in.
            const bool sliding = m.motion_cfg && m.motion_cfg->transform &&
                                 config.anchor != ModalAnchor::Center &&
                                 !motion::is_reduced();
            float panel_alpha = sliding ? 1.f : std::clamp(presence_value, 0.f, 1.f);
            if (m.motion_cfg && motion::is_reduced())
                panel_alpha = std::clamp(presence_value, 0.f, 1.f);
            if (m.motion_cfg)
                panel_alpha *= 1.f - push * (1.f - m.motion_cfg->push_back_opacity);
            entity.template addComponentIfMissing<HasOpacity>().value *= panel_alpha;

            if (m.motion_cfg &&
                (m.motion_cfg->transform || m.motion_cfg->push_back ||
                 m.motion_cfg->drag_to_close)) {
                auto &mods = entity.template addComponentIfMissing<HasUIModifiers>();
                const float travel =
                    (m.motion_cfg->transform && !motion::is_reduced() &&
                     !m.exit_from_drag)
                        ? 1.f - std::clamp(presence_value, 0.f, 1.f)
                        : 0.f;
                if (config.anchor == ModalAnchor::Center) {
                    mods.scale *= 1.f - travel *
                        (1.f - m.motion_cfg->center_from_scale);
                } else if (horizontal) {
                    mods.translate_x += close_way * travel * extent;
                } else {
                    mods.translate_y += close_way * travel * extent;
                }
                mods.scale *= 1.f - (motion::is_reduced() ? 0.f : push) *
                                        (1.f - m.motion_cfg->push_back_scale);
                const float drag = drag_track.value_or(0.f);
                const float shown =
                    (motion::is_reduced() && !m.dragging)
                        ? 0.f
                        : drag < 0.f ? -rubber_band(-drag, extent) : drag;
                if (horizontal) mods.translate_x += close_way * shown;
                else mods.translate_y += close_way * shown;
            }

            // Add title if specified
            if (!config.title.empty()) {
                auto header_cfg = part_config(
                    ComponentConfig{}
                        .with_size(ComponentSize{percent(1.0f), chrome_size(36)})
                        .with_flex_direction(FlexDirection::Row)
                        .with_justify_content(JustifyContent::SpaceBetween)
                        .with_align_items(AlignItems::Center)
                        // Title belongs with its message, not floating between
                        // it and the panel edge.
                        .with_margin(Margin{.bottom = chrome_size(8)})
                        .with_render_layer(config.render_layer)
                        .with_debug_name(config.part_name("modal_header")),
                    // The header holds no text of its own, so the dialog font
                    // belongs on the title and close button inside it.
                    std::nullopt, config.header_config);
                header_cfg.with_flex_direction(FlexDirection::Row);
                pin_part(header_cfg, "", config.part_name("modal_header"), config.render_layer);
                auto header = div(ctx, mk(entity, 0), header_cfg);

                auto title_cfg = part_config(
                    ComponentConfig{}
                        .with_label(config.title)
                        .with_size(ComponentSize{expand(), percent(1.0f)})
                        // Was the body's own 18px, so the title did not read
                        // as one. One step up the scale from the body.
                        .with_font_size(chrome_size(TypographyScale::BASE_SIZE_720P * TypographyScale::RATIO))
                        .with_font_weight(colors::FontWeight::Bold)
                        .with_auto_text_color(true)
                        .with_render_layer(config.render_layer)
                        .with_debug_name(config.part_name("modal_title")),
                    config.font_name, config.title_config);
                pin_part(title_cfg, config.title, config.part_name("modal_title"),
                         config.render_layer);
                div(ctx, mk(header.ent(), 0), title_cfg);

                if (config.show_close_button) {
                    auto close_cfg = part_config(
                        ComponentConfig{}
                            .with_label("X")
                            .with_size(ComponentSize{chrome_size(36), chrome_size(36)})
                            .with_padding(Padding::all(pixels(0)))
                            .with_custom_background(colors::transparent())
                            .with_custom_text_color(colors::auto_text_color(
                                ctx.theme.surface, ctx.theme.font, ctx.theme.darkfont))
                            .with_corner_radius(ctx.theme.corner_radius.value_or(8.f))
                            .with_render_layer(config.render_layer)
                            .with_debug_name(config.part_name("modal_close")),
                        config.font_name, std::nullopt);
                    if (button(ctx, mk(header.ent(), 1), close_cfg)) {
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

        // ---- Shared dialog content helpers (consistent look across presets) --
        // Button emphasis for dialog action buttons.
        // Tertiary has its own look; as Neutral it matched the dismiss beside it.
        enum class DialogButton { Neutral, Primary, Danger, Tertiary };

        // A preset's ModalConfig: its own default size unless the caller
        // named one, plus whatever DialogConfig carries into the modal
        // itself. Padding and border fold into the panel overrides here,
        // after the panel config, which is what makes the dialog-level
        // spellings win -- and an empty Border survives the fold, so
        // without_border() really does remove the edge.
        static ModalConfig dialog_modal_config(const std::string &title,
                                               ui::Size default_width,
                                               ui::Size default_height,
                                               const DialogConfig &dialog) {
            ModalConfig config;
            config.with_size(dialog.width.value_or(default_width),
                             dialog.height.value_or(default_height))
                .with_title(title)
                .with_show_close_button(dialog.show_close_button.value_or(false));
            if (dialog.closed_by) config.with_closed_by(*dialog.closed_by);
            if (dialog.backdrop_color)
                config.with_backdrop_color(*dialog.backdrop_color);
            if (dialog.anchor) config.with_anchor(*dialog.anchor);
            config.font_name = dialog.font_name;
            config.debug_name_prefix = dialog.debug_name_prefix;
            config.header_config = dialog.header_config;
            config.title_config = dialog.title_config;
            config.enter_motion = dialog.enter_motion;
            config.exit_motion = dialog.exit_motion;
            config.overlay_motion = dialog.overlay_motion;
            if (dialog.panel_config || dialog.padding || dialog.border) {
                auto panel = dialog.panel_config.value_or(
                    ui::imm::ComponentConfig{});
                if (dialog.padding) panel.with_padding(*dialog.padding);
                if (dialog.border) panel.border_config = *dialog.border;
                config.panel_overrides = std::move(panel);
            }
            return config;
        }

        // Wrapping, comfortably-padded message body. Uses a fixed height (not
        // expand()) so it never eats the button row's space (expand is greedy
        // and would overlap a fixed-height sibling). Explicit font size is
        // required for wrapping.
        //
        // Font uses h720 like every box in this file. Mixing an h720 box with a
        // fixed-pixel font means the box shrinks below 720p while the text does
        // not, and the content overflows the dialog.
        static void dialog_message(ui::imm::HasUIContext auto &ctx,
                                   ui::imm::EntityParent ep_pair,
                                   const std::string &message,
                                   int content_layer,
                                   const DialogConfig &dialog,
                                   ui::imm::ComponentConfig base) {
            auto cfg = part_config(std::move(base), dialog.font_name,
                                   dialog.body_config);
            pin_part(cfg, message, dialog.part_name("dialog_message"), content_layer);
            ui::imm::div(ctx, ep_pair, cfg);
        }

        static void dialog_message(ui::imm::HasUIContext auto &ctx,
                                   ui::imm::EntityParent ep_pair,
                                   const std::string &message,
                                   int content_layer,
                                   const DialogConfig &dialog) {
            using namespace ui;
            using namespace ui::imm;
            dialog_message(
                ctx, ep_pair, message, content_layer, dialog,
                ComponentConfig{}
                    .with_label(message)
                    .with_size(ComponentSize{percent(1.0f), h720(96)})
                    .with_padding(Spacing::sm)
                    .with_font_size(TypographyScale::base())
                    .with_text_overflow(TextOverflow::Wrap)
                    .with_render_layer(content_layer)
                    .with_debug_name(dialog.part_name("dialog_message")));
        }

        // Right-aligned action row (STYLE_GUIDE §3: actions trail, right-aligned).
        static ui::imm::ElementResult dialog_button_row(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            int content_layer, const DialogConfig &dialog) {
            using namespace ui;
            using namespace ui::imm;
            auto cfg = part_config(
                ComponentConfig{}
                    .with_size(ComponentSize{percent(1.0f), h720(56)})
                    .with_flex_direction(FlexDirection::Row)
                    .with_justify_content(JustifyContent::FlexEnd)
                    .with_align_items(AlignItems::Center)
                    .with_flex_wrap(FlexWrap::NoWrap)
                    .with_padding(Padding{.right = DefaultSpacing::medium()})
                    .with_render_layer(content_layer)
                    .with_debug_name(dialog.part_name("dialog_buttons")),
                std::nullopt, dialog.actions_config);
            cfg.with_flex_direction(FlexDirection::Row);
            // After the part config, because FlexStart reads as unset there
            // and a left-aligned row has to be sayable somewhere.
            if (dialog.actions_justify)
                cfg.with_justify_content(*dialog.actions_justify);
            pin_part(cfg, "", dialog.part_name("dialog_buttons"), content_layer);
            return div(ctx, ep_pair, cfg);
        }

        // One dialog action button: fixed width (children()+padding renders
        // wider than its allocated box and escapes the row), 44px tall hit
        // target, centered label, leading gap so buttons never touch, colored by
        // emphasis. Returns true on click.
        static bool dialog_button(ui::imm::HasUIContext auto &ctx,
                                  ui::imm::EntityParent ep_pair,
                                  const std::string &label, DialogButton kind,
                                  int content_layer,
                                  const DialogConfig &dialog) {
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
            if (dialog.font_name) cfg.font_name = *dialog.font_name;
            if (dialog.action_config)
                cfg.apply_overrides_from(*dialog.action_config);
            const auto &emphasis =
                kind == DialogButton::Primary    ? dialog.primary_action_config
                : kind == DialogButton::Danger   ? dialog.danger_action_config
                : kind == DialogButton::Tertiary ? dialog.tertiary_action_config
                                                 : dialog.neutral_action_config;
            if (emphasis) cfg.apply_overrides_from(*emphasis);
            // The gap is a leading margin, and a zero margin reads as unset
            // in an override, so the dialog-level spelling lands last. Only
            // the left side moves; a part config's other margins stand.
            if (dialog.action_gap) cfg.margin.left = *dialog.action_gap;
            pin_part(cfg, label,
                     dialog.part_name(
                         kind == DialogButton::Primary    ? "dialog_action_primary"
                         : kind == DialogButton::Danger   ? "dialog_action_danger"
                         : kind == DialogButton::Tertiary ? "dialog_action_tertiary"
                                                          : "dialog_action_neutral"),
                     content_layer);
            return button(ctx, ep_pair, cfg);
        }

        // Content-layer readback: children must draw above the (depth-adjusted)
        // modal panel or they render behind it.
        static int content_layer_of(ui::imm::ElementResult &result) {
            if (result.ent().template has<Modal>())
                return result.ent().template get<Modal>().render_layer;
            return static_cast<int>(RenderLayer::Modal);
        }

        // Helper to create info dialog content
        static ui::imm::ElementResult create_info_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            bool &open, const std::string &title, const std::string &message,
            const std::string &button_label,
            const DialogConfig &dialog) {
            using namespace ui;
            using namespace ui::imm;

            auto result = modal_impl(
                ctx, ep_pair, open,
                dialog_modal_config(title, h720(420), h720(280), dialog));

            if (result) {
                int content_layer = content_layer_of(result);
                dialog_message(ctx, mk(result.ent(), 0), message, content_layer,
                               dialog);
                auto button_row =
                    dialog_button_row(ctx, mk(result.ent(), 1), content_layer, dialog);
                if (dialog_button(ctx, mk(button_row.ent(), 0), button_label,
                                  DialogButton::Primary, content_layer, dialog)) {
                    open = false;
                }
            }

            return result;
        }

        // Helper to create confirm dialog content.
        // danger=true styles the confirm action as destructive (Error color);
        // the safe action (Cancel) sits leftmost so it's the calm default.
        static ModalResult create_confirm_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            bool &open, const std::string &title, const std::string &message,
            const std::string &confirm_label, const std::string &cancel_label,
            const DialogConfig &dialog, bool danger = false) {
            using namespace ui;
            using namespace ui::imm;

            DialogResult dialog_result = DialogResult::Pending;

            auto result = modal_impl(
                ctx, ep_pair, open,
                dialog_modal_config(title, h720(540), h720(280), dialog));

            if (result) {
                int content_layer = content_layer_of(result);
                dialog_message(ctx, mk(result.ent(), 0), message, content_layer,
                               dialog);
                auto row =
                    dialog_button_row(ctx, mk(result.ent(), 1), content_layer, dialog);

                // Cancel first (leftmost of the right-aligned cluster) = calm
                // default; confirm/destructive action trails on the right.
                if (dialog_button(ctx, mk(row.ent(), 0), cancel_label,
                                  DialogButton::Neutral, content_layer, dialog)) {
                    dialog_result = DialogResult::Cancelled;
                    open = false;
                }
                if (dialog_button(ctx, mk(row.ent(), 1), confirm_label,
                                  danger ? DialogButton::Danger
                                         : DialogButton::Primary,
                                  content_layer, dialog)) {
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
        static ModalResult create_fyi_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            bool &open, const std::string &title, const std::string &message,
            const std::string &primary_label, const std::string &dismiss_label,
            const std::string &tertiary_label,
            const DialogConfig &dialog) {
            using namespace ui;
            using namespace ui::imm;

            DialogResult dialog_result = DialogResult::Pending;

            auto result = modal_impl(
                ctx, ep_pair, open,
                dialog_modal_config(title, h720(640), h720(280), dialog));

            if (result) {
                int content_layer = content_layer_of(result);
                dialog_message(ctx, mk(result.ent(), 0), message, content_layer,
                               dialog);
                auto row =
                    dialog_button_row(ctx, mk(result.ent(), 1), content_layer, dialog);

                // Left-to-right: tertiary (if any), dismiss, primary (emphasis,
                // rightmost).
                if (!tertiary_label.empty()) {
                    if (dialog_button(ctx, mk(row.ent(), 0), tertiary_label,
                                      DialogButton::Tertiary, content_layer,
                                      dialog)) {
                        dialog_result = DialogResult::Custom;
                        open = false;
                    }
                }
                if (dialog_button(ctx, mk(row.ent(), 1), dismiss_label,
                                  DialogButton::Neutral, content_layer, dialog)) {
                    dialog_result = DialogResult::Cancelled;
                    open = false;
                }
                if (dialog_button(ctx, mk(row.ent(), 2), primary_label,
                                  DialogButton::Primary, content_layer, dialog)) {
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
        static ModalResult create_prompt_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            bool &open, std::string &value, const std::string &title,
            const std::string &message, const std::string &ok_label,
            const std::string &cancel_label, const DialogConfig &dialog) {
            using namespace ui;
            using namespace ui::imm;

            DialogResult dialog_result = DialogResult::Pending;

            // Field and dialog heights in h720 like every box here, and the
            // text area's line height below matches, or a 600px screen would
            // shrink the box around fixed-pixel rows and clip the last one.
            const float field_h =
                dialog.input_lines
                    ? 8.f + 22.f * static_cast<float>(*dialog.input_lines)
                    : 40.f;
            const float default_h = 300.f + std::max(0.f, field_h - 40.f);
            auto result = modal_impl(
                ctx, ep_pair, open,
                dialog_modal_config(title, h720(540), h720(default_h), dialog));

            if (result) {
                int content_layer = content_layer_of(result);

                // Prompt message: fixed height so the field + buttons fit.
                dialog_message(
                    ctx, mk(result.ent(), 0), message, content_layer, dialog,
                    ComponentConfig{}
                        .with_label(message)
                        .with_size(ComponentSize{percent(1.0f), h720(56)})
                        .with_padding(Spacing::md)
                        .with_font_size(h720(18.0f))
                        .with_text_overflow(TextOverflow::Wrap)
                        .with_render_layer(content_layer));

                auto input_cfg = part_config(
                    ComponentConfig{}
                        // expand(), not percent: percent ignores the margins
                        // and the field ran past the dialog's right edge.
                        .with_size(ComponentSize{expand(), h720(field_h)})
                        .with_margin(
                            Margin{.left = DefaultSpacing::medium(),
                                   .right = DefaultSpacing::medium()})
                        .with_background(Theme::Usage::Background)
                        .with_rounded_corners(RoundedCorners().all_round())
                        .with_corner_radius(ctx.theme.corner_radius.value_or(8.f))
                        .with_escape_blurs(false)
                        .with_render_layer(content_layer),
                    dialog.font_name, dialog.input_config);
                // Escape belongs to the modal, not the field: a prompt that
                // blurred first would need two Escapes to cancel. The text
                // area never blurs on Escape at all, so both fields leave
                // the press where the close watcher can see it.
                input_cfg.with_escape_blurs(false);
                pin_part(input_cfg, "", dialog.part_name("dialog_input"), content_layer);
                if (dialog.input_lines) {
                    // Multiline wins over a single_line in input_config, and
                    // the line height only fills an absence: a caller who
                    // named one in input_config keeps it.
                    input_cfg.text_area_single_line = false;
                    if (!input_cfg.text_area_line_height)
                        input_cfg.with_line_height(h720(22.f));
                }
                // One call site either way, so a prompt that gains lines
                // keeps its draft, caret and undo instead of becoming a
                // second field.
                input_cfg.with_multiline(dialog.input_lines.has_value());
                imm::text_field(ctx, mk(result.ent(), 1), value, input_cfg);

                auto row =
                    dialog_button_row(ctx, mk(result.ent(), 2), content_layer, dialog);
                if (dialog_button(ctx, mk(row.ent(), 0), cancel_label,
                                  DialogButton::Neutral, content_layer, dialog)) {
                    dialog_result = DialogResult::Cancelled;
                    open = false;
                }
                if (dialog_button(ctx, mk(row.ent(), 1), ok_label,
                                  DialogButton::Primary, content_layer, dialog)) {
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
    };  // struct detail

    // Check if any modal is currently active
    static bool is_active() {
        auto &root = detail::get_modal_root();
        return !root.modal_stack.empty();
    }

    // Get the topmost modal entity ID
    // Returns -1 if no modals are open
    static EntityID top_modal() {
        auto &root = detail::get_modal_root();
        if (root.modal_stack.empty()) {
            return -1;
        }
        return root.modal_stack.back();
    }

    // Check if an entity should receive input (is in topmost modal or no modal
    // active)
    static bool should_receive_input(EntityID entity_id) {
        const EntityID top = detail::effective_top();
        if (top == -1) return true;
        return detail::is_entity_in_tree(top, entity_id);
    }

    // Close a modal programmatically
    // This sets a pending_close flag that modal_impl will check
    static void close(EntityID modal_id,
                      DialogResult result = DialogResult::Dismissed,
                      const std::string &return_value = "") {
        OptEntity opt = ui::UICollectionHolder::getEntityForID(modal_id);
        if (!opt.has_value()) return;

        Entity &entity = opt.asE();
        if (!entity.has<Modal>()) return;

        Modal &m = entity.get<Modal>();
        m.return_value = return_value;
        m.request_close(result);
        // Note: modal_impl will handle stack removal when it processes the
        // close
    }

    // System to handle escape key and backdrop clicks for modal closing
    template<InputActionLike InputAction>
    struct ModalCloseWatcherSystem : ui::SystemWithUIContext<Modal> {
        ui::UIContext<InputAction> *context = nullptr;
        input::MousePosition press_pos{};
        EntityID previous_top = -1;
        EntityID pressed_modal = -1;

        virtual void once(float) override {
            context =
                EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
            if (!context) return;

            auto &root = detail::get_modal_root();
            (void)root;
            const EntityID top_id = detail::effective_top();

            // Track mouse press state for backdrop click detection
            if (context->mouse.just_pressed) {
                press_pos = context->mouse.pos;
                pressed_modal = previous_top == top_id ? top_id : -1;
            }
            previous_top = top_id;
            if (top_id == -1) {
                pressed_modal = -1;
                return;
            }

            // Handle escape key for topmost modal
            OptEntity top_opt = ui::UICollectionHolder::getEntityForID(top_id);
            if (!top_opt.has_value()) return;

            Entity &top_entity = top_opt.asE();
            if (!top_entity.has<Modal>()) return;

            Modal &top_modal = top_entity.get<Modal>();

            // Check for escape key (via InputAction if available)
            if constexpr (magic_enum::enum_contains<InputAction>("MenuBack")) {
                if (context->last_action == InputAction::MenuBack &&
                    context->is_dismissal_top(top_id) &&
                    !detail::focus_in_temporary_layer(*context)) {
                    context->pressed(InputAction::MenuBack);
                    if (top_modal.closed_by == ClosedBy::CloseRequest ||
                        top_modal.closed_by == ClosedBy::Any) {
                        modal::close(top_id, DialogResult::Cancelled);
                    }
                }
            }

            // Handle backdrop click for light dismiss
            if (top_modal.closed_by == ClosedBy::Any && pressed_modal == top_id &&
                context->is_dismissal_top(top_id) &&
                !context->dismissal_press_claimed &&
                context->mouse.just_released) {
                // Check if click was outside the modal
                if (!ui::is_point_inside_entity_tree(top_id, press_pos) &&
                    !ui::is_point_inside_entity_tree(top_id,
                                                     context->mouse.pos)) {
                    modal::close(top_id, DialogResult::Dismissed);
                }
            }
            if (context->mouse.just_released) pressed_modal = -1;
        }

        virtual void for_each_with(Entity &, ui::UIComponent &, Modal &,
                                   float) override {
            // All work done in once()
        }
    };

    // System to block input to elements outside the topmost modal
    template<InputActionLike InputAction>
    struct ModalInputBlockSystem : ui::SystemWithUIContext<> {
        ui::UIContext<InputAction> *context = nullptr;
        static constexpr const char *GATE_NAME = "modal";

        virtual void once(float) override {
            context =
                EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
            if (!context) return;

            auto &root = detail::get_modal_root();

            std::erase_if(root.modal_stack, [&](EntityID id) {
                auto opt = ui::UICollectionHolder::getEntityForID(id);
                if (!opt.valid() || !opt->template has<ui::UIComponent>()) return true;
                if (opt->template get<ui::UIComponent>().was_rendered_to_screen) return false;
                if (opt->template has<Modal>()) {
                    auto &m = opt->template get<Modal>();
                    if (context->focus_id == context->ROOT ||
                        detail::is_entity_in_tree(id, context->focus_id))
                        context->restore_focus(m.previously_focused_element);
                    m.was_open_last_frame = false;
                    m.pending_close = false;
                    m.phase = Modal::Phase::Hidden;
                }
                return true;
            });
            detail::sync_input(*context);
        }

        virtual void for_each_with(Entity &, ui::UIComponent &,
                                   float) override {
            // All work done in once()
        }
    };

    // System to trap focus within the topmost modal
    template<InputActionLike InputAction>
    struct ModalFocusTrapSystem : ui::SystemWithUIContext<> {
        ui::UIContext<InputAction> *context = nullptr;

        virtual void once(float) override {
            context =
                EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
            if (!context) return;

            const EntityID top_id = detail::effective_top();
            if (top_id == -1) return;

            // If focus is outside the modal, try to move it inside
            if (context->focus_id != context->ROOT &&
                !detail::is_entity_in_tree(top_id, context->focus_id)) {
                // Reset focus to ROOT so the modal can grab it
                context->focus_id = context->ROOT;
            }
        }

        virtual void for_each_with(Entity &, ui::UIComponent &,
                                   float) override {
            // All work done in once()
        }
    };

    // ============================================================
    // Registration (Public)
    // ============================================================

    static void add_singleton_components(Entity &singleton) {
        detail::init_singleton(singleton);
    }

    static void enforce_singletons(SystemManager &) {
        if (!EntityHelper::get_default_collection()
                 .has_singleton<ModalRoot>()) {
            Entity &singleton = EntityHelper::createEntity();
            detail::init_singleton(singleton);
        }
    }

    // Non-templated version for PluginCore concept compatibility
    static void register_update_systems(SystemManager &) {
        // Note: For actual modal functionality, use the templated version:
        // modal::register_update_systems<YourInputAction>(sm);
    }

    template<InputActionLike InputAction>
    static void register_update_systems(SystemManager &sm) {
        sm.register_update_system(
            std::make_unique<ModalCloseWatcherSystem<InputAction>>());
        sm.register_update_system(
            std::make_unique<ModalInputBlockSystem<InputAction>>());
        sm.register_update_system(
            std::make_unique<ModalFocusTrapSystem<InputAction>>());
    }

    // No render systems: the backdrop div draws the dim (presence-faded).
    template<InputActionLike InputAction>
    static void register_render_systems(SystemManager &) {}

    // ============================================================
    // Convenience Helpers (Public)
    // ============================================================

    // Every preset takes a DialogConfig last, and the ones whose labels
    // have defaults also take it in the labels' place, so restyling a plain
    // confirm doesn't mean restating "OK" and "Cancel" to reach it.

    // modal::info - Single button acknowledgment
    static ui::imm::ElementResult info(ui::imm::HasUIContext auto &ctx,
                                       ui::imm::EntityParent ep_pair,
                                       bool &open, const std::string &title,
                                       const std::string &message,
                                       const std::string &button_label = "OK",
                                       const DialogConfig &dialog = {}) {
        return detail::create_info_content(ctx, ep_pair, open, title, message,
                                           button_label, dialog);
    }
    static ui::imm::ElementResult info(ui::imm::HasUIContext auto &ctx,
                                       ui::imm::EntityParent ep_pair,
                                       bool &open, const std::string &title,
                                       const std::string &message,
                                       const DialogConfig &dialog) {
        return info(ctx, ep_pair, open, title, message, "OK", dialog);
    }

    // modal::confirm - Two button confirmation
    // Returns ModalResult with dialog_result set to Confirmed/Cancelled
    static ModalResult confirm(ui::imm::HasUIContext auto &ctx,
                               ui::imm::EntityParent ep_pair, bool &open,
                               const std::string &title,
                               const std::string &message,
                               const std::string &confirm_label = "OK",
                               const std::string &cancel_label = "Cancel",
                               const DialogConfig &dialog = {}) {
        return detail::create_confirm_content(ctx, ep_pair, open, title,
                                              message, confirm_label,
                                              cancel_label, dialog);
    }
    static ModalResult confirm(ui::imm::HasUIContext auto &ctx,
                               ui::imm::EntityParent ep_pair, bool &open,
                               const std::string &title,
                               const std::string &message,
                               const DialogConfig &dialog) {
        return confirm(ctx, ep_pair, open, title, message, "OK", "Cancel",
                       dialog);
    }

    // modal::confirm_danger - Two button confirm for destructive actions.
    // The confirm button is styled with the Error color; Cancel is the calm
    // default (leftmost). Returns Confirmed/Cancelled/Dismissed.
    static ModalResult confirm_danger(
        ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
        bool &open, const std::string &title, const std::string &message,
        const std::string &confirm_label = "Delete",
        const std::string &cancel_label = "Cancel",
        const DialogConfig &dialog = {}) {
        return detail::create_confirm_content(ctx, ep_pair, open, title,
                                              message, confirm_label,
                                              cancel_label, dialog,
                                              /*danger=*/true);
    }
    static ModalResult confirm_danger(ui::imm::HasUIContext auto &ctx,
                                      ui::imm::EntityParent ep_pair,
                                      bool &open, const std::string &title,
                                      const std::string &message,
                                      const DialogConfig &dialog) {
        return confirm_danger(ctx, ep_pair, open, title, message, "Delete",
                              "Cancel", dialog);
    }

    // modal::prompt - Text input dialog. On OK, `value` holds the entered text
    // and the result is Confirmed.
    static ModalResult prompt(ui::imm::HasUIContext auto &ctx,
                              ui::imm::EntityParent ep_pair, bool &open,
                              std::string &value, const std::string &title,
                              const std::string &message,
                              const std::string &ok_label = "OK",
                              const std::string &cancel_label = "Cancel",
                              const DialogConfig &dialog = {}) {
        return detail::create_prompt_content(ctx, ep_pair, open, value, title,
                                             message, ok_label, cancel_label,
                                             dialog);
    }
    static ModalResult prompt(ui::imm::HasUIContext auto &ctx,
                              ui::imm::EntityParent ep_pair, bool &open,
                              std::string &value, const std::string &title,
                              const std::string &message,
                              const DialogConfig &dialog) {
        return prompt(ctx, ep_pair, open, value, title, message, "OK",
                      "Cancel", dialog);
    }

    // modal::fyi - Three button with tertiary option
    // Returns ModalResult with dialog_result set to
    // Confirmed/Cancelled/Custom
    static ModalResult fyi(ui::imm::HasUIContext auto &ctx,
                           ui::imm::EntityParent ep_pair, bool &open,
                           const std::string &title, const std::string &message,
                           const std::string &primary_label,
                           const std::string &dismiss_label,
                           const std::string &tertiary_label = "",
                           const DialogConfig &dialog = {}) {
        return detail::create_fyi_content(ctx, ep_pair, open, title, message,
                                          primary_label, dismiss_label,
                                          tertiary_label, dialog);
    }
};

template <typename InputAction> struct ModalPlugin {
    void install(PluginContext &ctx) const {
        ctx.ensure_singleton<modal::ModalRoot>();
        ctx.add_system(Stage::Update,
                       std::make_unique<modal::ModalCloseWatcherSystem<InputAction>>());
        ctx.add_system(Stage::Update,
                       std::make_unique<modal::ModalInputBlockSystem<InputAction>>());
        ctx.add_system(Stage::Update,
                       std::make_unique<modal::ModalFocusTrapSystem<InputAction>>());
    }
};

// Free function for cleaner API: modal(ctx, ep, open, config)
inline ui::imm::ElementResult modal(ui::imm::HasUIContext auto &ctx,
                                    ui::imm::EntityParent ep_pair, bool &open,
                                    ModalConfig config = ModalConfig()) {
    return modal::detail::modal_impl(ctx, ep_pair, open, config);
}

// Overload that returns ModalResult with DialogResult included
inline modal::ModalResult modal_with_result(
    ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair, bool &open,
    ModalConfig config = ModalConfig()) {
    auto result = modal::detail::modal_impl(ctx, ep_pair, open, config);

    DialogResult dialog_result = DialogResult::Pending;
    if (!open && result.ent().template has<modal::Modal>()) {
        modal::Modal &m = result.ent().template get<modal::Modal>();
        if (m.result != DialogResult::Pending) {
            dialog_result = m.result;
        }
    }

    return {result, dialog_result};
}

// Compile-time verification that modal satisfies the PluginCore concept
// Note: Using struct keyword to disambiguate from the free function 'modal'
static_assert(developer::PluginCore<struct modal>,
              "modal must implement the core plugin interface");

}  // namespace afterhours
