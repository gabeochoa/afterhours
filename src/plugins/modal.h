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

constexpr size_t kPresenceTrack = 900;
constexpr size_t kBackdropTrack = 901;
constexpr size_t kPushBackTrack = 902;
constexpr size_t kDragTrack = 903;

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

// TODO eventually it would be nice to use ComponentConfig
// Modal configuration
struct ModalConfig {
    ui::Size width = ui::h720(400);
    ui::Size height = ui::h720(200);
    std::string title;
    ModalAnchor anchor = ModalAnchor::Center;
    std::optional<ui::imm::ComponentConfig> panel;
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
        EntityHandle previously_focused_element = EntityHandle::invalid();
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
                       EntityHandle focus_to_restore) {
            result = DialogResult::Pending;
            backdrop_color = config.backdrop_color;
            closed_by = config.closed_by;
            show_close_button = config.show_close_button;
            render_layer = config.render_layer;
            title = config.title;
            previously_focused_element = focus_to_restore;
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
                                                        kBackdropTrack, 0.f));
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

        static float resolve_size(const ui::Size &size, int screen_w,
                                  int screen_h) {
            switch (size.dim) {
                case ui::Dim::Pixels:
                    return size.value;
                case ui::Dim::ScreenPercent:
                    return size.value * static_cast<float>(screen_h);
                case ui::Dim::Percent:
                    return size.value * static_cast<float>(screen_w);
                case ui::Dim::None:
                case ui::Dim::Text:
                case ui::Dim::Children:
                case ui::Dim::Expand:
                default:
                    return size.value;
            }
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

        // Internal implementation for creating a modal
        static ui::imm::ElementResult modal_impl(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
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
            auto &tracks =
                entity.template addComponentIfMissing<motion::HasTracks>();
            auto &presence = tracks.template track<float>(kPresenceTrack);
            auto &backdrop_track = tracks.template track<float>(kBackdropTrack);
            auto &push_track = tracks.template track<float>(kPushBackTrack);
            auto &drag_track = tracks.template track<float>(kDragTrack);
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
                    m.open_with(config, ctx.capture_focus());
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

            // Drag to close, along the edge the panel came from (down for a
            // centred one). Only the effective top, only from the panel
            // itself: a press that landed on a button or a field belongs to
            // that control, which hot_id already knows.
            const bool horizontal = config.anchor == ModalAnchor::Left ||
                                    config.anchor == ModalAnchor::Right;
            const float extent = horizontal ? width_px : height_px;
            const float close_way =
                (config.anchor == ModalAnchor::Left ||
                 config.anchor == ModalAnchor::Top) ? -1.f : 1.f;
            if (m.motion_cfg && m.motion_cfg->drag_to_close &&
                !m.exiting() && effective_top() == entity.id) {
                const auto &mouse = ctx.mouse;
                const float axis = horizontal ? mouse.pos.x : mouse.pos.y;
                RectangleType panel_rect{x_pos, y_pos, width_px, height_px};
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
                        .with_debug_name("modal_backdrop"));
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
                    .with_debug_name("modal"));
            panel_config.with_render_layer(config.render_layer);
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

        // ---- Shared dialog content helpers (consistent look across presets) --
        // Button emphasis for dialog action buttons.
        // Tertiary has its own look; as Neutral it matched the dismiss beside it.
        enum class DialogButton { Neutral, Primary, Danger, Tertiary };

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
        static ui::imm::ElementResult dialog_button_row(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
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
        static bool dialog_button(ui::imm::HasUIContext auto &ctx,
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
        static int content_layer_of(ui::imm::ElementResult &result) {
            if (result.ent().template has<Modal>())
                return result.ent().template get<Modal>().render_layer;
            return static_cast<int>(RenderLayer::Modal);
        }

        // Helper to create info dialog content
        static ui::imm::ElementResult create_info_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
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
        static ModalResult create_confirm_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            bool &open, const std::string &title, const std::string &message,
            const std::string &confirm_label, const std::string &cancel_label,
            bool danger = false) {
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
        static ModalResult create_fyi_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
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
        static ModalResult create_prompt_content(
            ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
            bool &open, std::string &value, const std::string &title,
            const std::string &message, const std::string &ok_label,
            const std::string &cancel_label) {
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

                imm::text_input(
                    ctx, mk(result.ent(), 1), value,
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

    // modal::info - Single button acknowledgment
    static ui::imm::ElementResult info(ui::imm::HasUIContext auto &ctx,
                                       ui::imm::EntityParent ep_pair,
                                       bool &open, const std::string &title,
                                       const std::string &message,
                                       const std::string &button_label = "OK") {
        return detail::create_info_content(ctx, ep_pair, open, title, message,
                                           button_label);
    }

    // modal::confirm - Two button confirmation
    // Returns ModalResult with dialog_result set to Confirmed/Cancelled
    static ModalResult confirm(ui::imm::HasUIContext auto &ctx,
                               ui::imm::EntityParent ep_pair, bool &open,
                               const std::string &title,
                               const std::string &message,
                               const std::string &confirm_label = "OK",
                               const std::string &cancel_label = "Cancel") {
        return detail::create_confirm_content(
            ctx, ep_pair, open, title, message, confirm_label, cancel_label);
    }

    // modal::confirm_danger - Two button confirm for destructive actions.
    // The confirm button is styled with the Error color; Cancel is the calm
    // default (leftmost). Returns Confirmed/Cancelled/Dismissed.
    static ModalResult confirm_danger(
        ui::imm::HasUIContext auto &ctx, ui::imm::EntityParent ep_pair,
        bool &open, const std::string &title, const std::string &message,
        const std::string &confirm_label = "Delete",
        const std::string &cancel_label = "Cancel") {
        return detail::create_confirm_content(ctx, ep_pair, open, title, message,
                                              confirm_label, cancel_label,
                                              /*danger=*/true);
    }

    // modal::prompt - Text input dialog. On OK, `value` holds the entered text
    // and the result is Confirmed.
    static ModalResult prompt(ui::imm::HasUIContext auto &ctx,
                              ui::imm::EntityParent ep_pair, bool &open,
                              std::string &value, const std::string &title,
                              const std::string &message,
                              const std::string &ok_label = "OK",
                              const std::string &cancel_label = "Cancel") {
        return detail::create_prompt_content(ctx, ep_pair, open, value, title,
                                             message, ok_label, cancel_label);
    }

    // modal::fyi - Three button with tertiary option
    // Returns ModalResult with dialog_result set to
    // Confirmed/Cancelled/Custom
    static ModalResult fyi(ui::imm::HasUIContext auto &ctx,
                           ui::imm::EntityParent ep_pair, bool &open,
                           const std::string &title, const std::string &message,
                           const std::string &primary_label,
                           const std::string &dismiss_label,
                           const std::string &tertiary_label = "") {
        return detail::create_fyi_content(ctx, ep_pair, open, title, message,
                                          primary_label, dismiss_label,
                                          tertiary_label);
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
