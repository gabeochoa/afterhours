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
            exit_motion = config.exit_motion;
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

        static bool focus_in_temporary_layer(ui::UIContextCore &ctx) {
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

        static void sync_input(ui::UIContextCore &ctx) {
            const auto &stack = get_modal_root().modal_stack;
            if (stack.empty()) { ctx.remove_input_gate("modal"); return; }
            const auto top = stack.back();
            bool exiting = false;
            if (auto opt = ui::UICollectionHolder::getEntityForID(top);
                opt.valid() && opt->template has<Modal>())
                exiting = opt->template get<Modal>().exiting();
            ctx.add_input_gate("modal", [top, exiting](EntityID id) {
                return id == -1 || (!exiting && is_entity_in_tree(top, id));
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

        // The prompt's field is a text_input, and text editing still
        // resolves its own action names in the typed path. So the compiled
        // dialog takes it as one function pointer the shell fills in for
        // the call, rather than a second copy of every preset per host
        // enum. Synchronous and borrowed: never stored.
        struct PromptField {
            void *context = nullptr;
            void (*build_fn)(void *, ui::imm::EntityParent, std::string &,
                             ui::imm::ComponentConfig) = nullptr;

            void build(ui::imm::EntityParent ep_pair, std::string &value,
                       ui::imm::ComponentConfig config) const {
                if (build_fn)
                    build_fn(context, ep_pair, value, std::move(config));
            }
        };

        template <typename Ctx>
        static PromptField prompt_field_for(Ctx &ctx) {
            return {&ctx, [](void *context, ui::imm::EntityParent ep_pair,
                             std::string &value,
                             ui::imm::ComponentConfig config) {
                        ui::imm::text_input(*static_cast<Ctx *>(context),
                                            ep_pair, value, std::move(config));
                    }};
        }

        // Button emphasis for dialog action buttons. Tertiary has its own
        // look; as Neutral it matched the dismiss beside it.
        enum class DialogButton { Neutral, Primary, Danger, Tertiary };

        // The bodies are in modal_impl.h, compiled once for any host enum.
        static ui::imm::ElementResult modal_impl(ui::UIContextCore &ctx,
                                                 ui::imm::EntityParent ep_pair,
                                                 bool &open, ModalConfig config);
        static void dialog_message(ui::UIContextCore &ctx,
                                   ui::imm::EntityParent ep_pair,
                                   const std::string &message,
                                   int content_layer);
        static ui::imm::ElementResult
        dialog_button_row(ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair,
                          int content_layer);
        static bool dialog_button(ui::UIContextCore &ctx,
                                  ui::imm::EntityParent ep_pair,
                                  const std::string &label, DialogButton kind,
                                  int content_layer);
        static int content_layer_of(ui::imm::ElementResult &result);
        static ui::imm::ElementResult create_info_content(
            ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair, bool &open,
            const std::string &title, const std::string &message,
            const std::string &button_label);
        static ModalResult create_confirm_content(
            ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair, bool &open,
            const std::string &title, const std::string &message,
            const std::string &confirm_label, const std::string &cancel_label,
            bool danger = false);
        static ModalResult create_fyi_content(
            ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair, bool &open,
            const std::string &title, const std::string &message,
            const std::string &primary_label, const std::string &dismiss_label,
            const std::string &tertiary_label);
        static ModalResult create_prompt_content(
            ui::UIContextCore &ctx, ui::imm::EntityParent ep_pair, bool &open,
            std::string &value, const std::string &title,
            const std::string &message, const std::string &ok_label,
            const std::string &cancel_label, PromptField field);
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
        auto &root = detail::get_modal_root();
        if (root.modal_stack.empty()) return true;

        EntityID top = root.modal_stack.back();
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
            const EntityID top_id = root.modal_stack.empty() ? -1 : root.modal_stack.back();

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

            auto &root = detail::get_modal_root();
            if (root.modal_stack.empty()) return;

            EntityID top_id = root.modal_stack.back();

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
        return detail::create_prompt_content(
            ctx, ep_pair, open, value, title, message, ok_label, cancel_label,
            detail::prompt_field_for(ctx));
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

#ifndef AH_COMPILED
#include "modal_impl.h"
#endif
