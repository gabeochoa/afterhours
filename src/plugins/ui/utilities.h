#pragma once

#include <array>
#include <map>
#include <string>
#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif

#include "text_cache.h"
#include "../../developer.h"
#include "../../ecs.h"
#include "../../logging.h"
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "../e2e_testing/test_input.h"
#include "../e2e_testing/visible_text.h"
#endif
#include "../../font_helper.h"
#include "../autolayout.h"
#include "../window_manager.h"
#include "entity_management.h"
#include "components.h"
#include "extension.h"
#include "context.h"
#include "ui_collection.h"

namespace afterhours {

namespace ui {

static inline void force_layout_and_print(
    Entity &root,
    window_manager::Resolution resolution = window_manager::Resolution()) {
    auto &ui_coll = UICollectionHolder::get().collection;
    ui_coll.merge_entity_arrays();
    auto comps = EntityQuery(ui_coll, {.ignore_temp_warning = true})
                     .whereHasComponent<ui::UIComponent>()
                     .gen();

    EntityID max_id = 0;
    for (Entity &entity : comps) {
        max_id = std::max(max_id, entity.id);
    }
    std::vector<Entity *> components(static_cast<size_t>(max_id) + 1, nullptr);
    for (Entity &entity : comps) {
        components[entity.id] = &entity;
    }

    if (resolution.width == 0 || resolution.height == 0) {
        Entity &e =
            EntityQuery()
                .whereHasComponent<window_manager::ProvidesCurrentResolution>()
                .gen_first_enforce();
        resolution = e.get<window_manager::ProvidesCurrentResolution>()
                         .current_resolution;
    }

    ui::AutoLayout::autolayout(root.get<ui::UIComponent>(), resolution,
                               components);
    print_debug_autolayout_tree(root, root.get<ui::UIComponent>());
}

enum struct InputValidationMode { None, LogOnly, Assert };

constexpr static InputValidationMode validation_mode =
#if defined(AFTER_HOURS_INPUT_VALIDATION_ASSERT)
    InputValidationMode::Assert;
#elif defined(AFTER_HOURS_INPUT_VALIDATION_LOG_ONLY)
    InputValidationMode::LogOnly;
#elif defined(AFTER_HOURS_INPUT_VALIDATION_NONE)
    InputValidationMode::None;
#else
    InputValidationMode::LogOnly;
#endif

// NOTE: i tried to write this as a constexpr function but
// the string joining wasnt working for me for some reason
#define validate_enum_has_value(enum_name, name, reason)                    \
    do {                                                                    \
        if constexpr (validation_mode == InputValidationMode::None) {       \
            /* Validation disabled - skip */                                \
        } else if constexpr (!magic_enum::enum_contains<enum_name>(name)) { \
            if constexpr (validation_mode == InputValidationMode::Assert) { \
                static_assert(false, "InputAction missing value '" name     \
                                     "'. Input used to " reason);           \
            } else if constexpr (validation_mode ==                         \
                                 InputValidationMode::LogOnly) {            \
                log_warn("InputAction missing value '" name                 \
                         "'. Input used to " reason);                       \
            }                                                               \
        }                                                                   \
    } while (0)

template<typename InputAction>
static void warn_missing_text_actions() {}

// Initialize the UI plugin. Creates the root UI entity and all singletons
// in the UI collection. Singletons are also registered in the default
// collection so external code (toast, modal, game code) can find them.
// Returns a reference to the root entity.
template<typename InputAction>
static Entity &init_ui_plugin() {
    auto &ui_coll = UICollectionHolder::get().collection;
    Entity &ui_root = ui_coll.createPermanentEntity();
#ifndef AFTER_HOURS_UI_SINGLE_COLLECTION
    // Grab the shared_ptr before anything else merges temp_entities
    auto root_shared = ui_coll.temp_entities.back();
#endif

    // UIContext
    ui_root.addComponent<UIContext<InputAction>>();
    ui_coll.registerSingleton<UIContext<InputAction>>(ui_root);
#ifndef AFTER_HOURS_UI_SINGLE_COLLECTION
    EntityHelper::registerSingleton<UIContext<InputAction>>(ui_root);
#endif

    // FontManager
    ui_root.addComponent<ui::FontManager>()
        .load_font(UIComponent::DEFAULT_FONT, get_default_font())
        .load_font(UIComponent::SYMBOL_FONT, get_default_font())
        .load_font(UIComponent::UNSET_FONT, get_unset_font());
    ui_coll.registerSingleton<ui::FontManager>(ui_root);
#ifndef AFTER_HOURS_UI_SINGLE_COLLECTION
    EntityHelper::registerSingleton<ui::FontManager>(ui_root);
#endif

    // TextMeasureCache
    auto &text_cache = ui_root.addComponent<ui::TextMeasureCache>();
    text_cache.set_measure_function([](std::string_view text,
                                       std::string_view font_name,
                                       float font_size, float spacing) {
        auto font_manager = EntityHelper::get_singleton_cmp<ui::FontManager>();
        if (!font_manager) {
            return Vector2Type{0.0f, 0.0f};
        }
        const std::string font_name_str(font_name);
        const std::string text_str(text);
        Font font = font_manager->get_font(font_name_str);
        return measure_text(font, text_str.c_str(), font_size, spacing);
    });
    ui_coll.registerSingleton<ui::TextMeasureCache>(ui_root);
#ifndef AFTER_HOURS_UI_SINGLE_COLLECTION
    EntityHelper::registerSingleton<ui::TextMeasureCache>(ui_root);
#endif

    // UIEntityMappingCache
    ui_root.addComponent<ui::UIEntityMappingCache>();
    ui_coll.registerSingleton<ui::UIEntityMappingCache>(ui_root);
#ifndef AFTER_HOURS_UI_SINGLE_COLLECTION
    EntityHelper::registerSingleton<ui::UIEntityMappingCache>(ui_root);
#endif

    // DragGroupState
    ui_root.addComponent<ui::DragGroupState>();
    ui_coll.registerSingleton<ui::DragGroupState>(ui_root);
#ifndef AFTER_HOURS_UI_SINGLE_COLLECTION
    EntityHelper::registerSingleton<ui::DragGroupState>(ui_root);
#endif

    // Root UI component
    ui_root.addComponent<ui::AutoLayoutRoot>();
    ui_root.addComponent<ui::UIComponentDebug>("ui_root");
    ui_root.addComponent<ui::UIComponent>(ui_root.id)
        .set_desired_width(ui::screen_pct(1.f))
        .set_desired_height(ui::screen_pct(1.f))
        .enable_font(ui::UIComponent::DEFAULT_FONT,
                     afterhours::ui::pixels(75.f));

    // Validate InputAction enum
    validate_enum_has_value(InputAction, "None", "any unmapped input");
    validate_enum_has_value(InputAction, "WidgetMod",
                            "while held, press WidgetNext to do WidgetBack");
    validate_enum_has_value(InputAction, "WidgetNext",
                            "'tab' forward between ui elements");
    validate_enum_has_value(InputAction, "WidgetBack",
                            "'tab' back between ui elements");
    validate_enum_has_value(InputAction, "WidgetPress", "click on element");
    warn_missing_text_actions<InputAction>();

    // In split-collection mode, also add root entity to default collection so
    // that screen systems (which iterate default collection entities via
    // for_each_with) can find it. In single-collection mode this is a no-op
    // since ui_coll IS the default collection.
#ifndef AFTER_HOURS_UI_SINGLE_COLLECTION
    auto &default_coll = EntityHelper::get_default_collection();
    default_coll.temp_entities.push_back(root_shared);
    default_coll.permanent_ids.insert(ui_root.id);
#endif

    return ui_root;
}

// Helper: run a list of systems on UI collection entities
inline void run_systems_on_ui_entities(
    std::vector<std::unique_ptr<SystemBase>> &systems, float dt,
    bool is_render = false) {
    auto &ui_coll = UICollectionHolder::get().collection;
    ui_coll.merge_entity_arrays();

    for (auto &system : systems) {
        if (!system->advance_lifecycle(dt)) continue;

        auto &entities = ui_coll.get_entities_for_mod();

        // Nested under the bridge the manager is already timing. Layout, hit
        // resolution, clicks and render were one aggregate remainder with a
        // bridge's name on it, so a per-draw regression inside the UI could
        // only be found by bisect -- the exact cost the hook was added for.
        SystemProfileScope profile_scope(
            system.get(), is_render ? SystemPhase::Render : SystemPhase::Update);
        system->once(dt);
        // should_iterate() was ignored here, unlike SystemManager's own loops.
        // A system that only wants singletons -- which the bridges are -- still
        // visited every UI entity to find the one holding them. puzzle profiled
        // that at 37% of a frame on a screen with no visible UI.
        //
        // Cleanup entities are skipped: a widget retired this frame but not yet
        // collected costs the same as a live one and cannot match anything.
        profile_scope.entity_count =
            run_system_over(*system, entities, dt, ui_coll, true);
        system->after(dt);

        if (is_render) {
            const SystemBase &csys = *system;
            csys.once(dt);
            run_system_over(csys, entities, dt, ui_coll, true);
            csys.after(dt);
        }
        publish_frame_schedule(*system);

        ui_coll.merge_entity_arrays();
    }
}


// The retained tree's validity, kept beside the bridges that move it.
template<typename InputAction>
inline UIContext<InputAction> *retained_context() {
    return EntityHelper::get_singleton_cmp<UIContext<InputAction>>();
}

// Say the layout no longer describes the app: a theme, a resolution or a
// state change no system saw. The next retained pass asks for a full frame
// instead of hit-testing last frame's rectangles.
template<typename InputAction>
inline void invalidate_retained_tree() {
    if (auto *ctx = retained_context<InputAction>()) {
        ctx->retained_tree_valid = false;
        ctx->retained_delivery_pending = false;
    }
}

template<typename InputAction>
inline void publish_retained_tree() {
    auto *ctx = retained_context<InputAction>();
    if (!ctx)
        return;
    ctx->tree_generation++;
    ctx->retained_tree_valid = true;
    ctx->retained_input_resolved = false;
    // A click or drag resolved in post-layout is read by the next emit, so
    // that emit has to happen: a retained pass in between would clear the
    // flag, and an on-demand host with nothing else scheduled would not
    // produce the frame at all.
    ctx->retained_delivery_pending = false;
    for (const auto &entity :
         UICollectionHolder::get().collection.get_entities()) {
        if (!entity)
            continue;
        if ((entity->has<HasClickListener>() &&
             entity->get<HasClickListener>().down) ||
            (entity->has<HasDragListener>() &&
             entity->get<HasDragListener>().down))
            ctx->retained_delivery_pending = true;
    }
    if (ctx->retained_delivery_pending)
        frame_loop::request_frame(frame_loop::FrameReason::State);
}

// Bridge system: runs ClearUIComponentChildren + BeginUIContextManager
// on UI collection entities.
template<typename InputAction>
struct UIPluginPreUpdateBridge : System<> {
    std::vector<std::unique_ptr<SystemBase>> systems;

    UIPluginPreUpdateBridge() {
        for (const auto &factory : imm::ui_extension_system_factories())
            systems.push_back(factory());
        systems.push_back(std::make_unique<ui::ClearUIComponentChildren>());
        systems.push_back(
            std::make_unique<ui::BeginUIContextManager<InputAction>>());
    }

    bool should_iterate() const override { return false; }

    virtual void once(float dt) override {
        // The tree is about to be cleared and rebuilt.
        invalidate_retained_tree<InputAction>();
        // Model thumbnails render here, before any UI pass opens a target
        // of its own.
        ui::update_inline_objects();
        run_systems_on_ui_entities(systems, dt);
    }
};

// Layout half of the post-build pass, split out as its own bridge.
template<typename InputAction>
inline std::vector<std::unique_ptr<SystemBase>> make_layout_systems() {
    std::vector<std::unique_ptr<SystemBase>> systems;
    systems.push_back(
        std::make_unique<ui::UpdateDropdownOptions<InputAction>>());
    systems.push_back(std::make_unique<ui::ClearVisibity>());
    systems.push_back(
        std::make_unique<ui::HandleDragGroupsPreLayout<InputAction>>());
    systems.push_back(std::make_unique<ui::BuildUIEntityMapping>());
    systems.push_back(
        std::make_unique<ui::PublishContextTheme<InputAction>>());
    systems.push_back(std::make_unique<ui::RunAutoLayout>());
    systems.push_back(std::make_unique<ui::MeasureScrollViews>());
    return systems;
}

// The input/finish half: everything after layout, ending the context.
template<typename InputAction>
inline std::vector<std::unique_ptr<SystemBase>> make_post_layout_systems() {
    std::vector<std::unique_ptr<SystemBase>> systems;
    systems.push_back(std::make_unique<
                  ui::TrackIfComponentWillBeRendered<InputAction>>());
    systems.push_back(std::make_unique<ui::HandleTabbing<InputAction>>());
    systems.push_back(
        std::make_unique<ui::DispatchShortcuts<InputAction>>());
    systems.push_back(
        std::make_unique<ui::InputExclusivitySystem<InputAction>>());
    systems.push_back(
        std::make_unique<ui::ResolveHitTarget<InputAction>>());
    systems.push_back(
        std::make_unique<ui::HandleScrollbarDrag<InputAction>>());
    systems.push_back(std::make_unique<ui::HandleClicks<InputAction>>());
    systems.push_back(
        std::make_unique<ui::HandleTrayNavigation<InputAction>>());
    systems.push_back(
        std::make_unique<ui::HandleScrollInput<InputAction>>());
    systems.push_back(std::make_unique<ui::SyncScrollViews>());
    systems.push_back(
        std::make_unique<ui::CloseDropdownOnClickOutside<InputAction>>());
    systems.push_back(std::make_unique<ui::HandleDrags<InputAction>>());
    systems.push_back(
        std::make_unique<ui::HandleDragGroupsPostLayout<InputAction>>());
    systems.push_back(std::make_unique<ui::HandleLeftRight<InputAction>>());
    systems.push_back(
        std::make_unique<ui::HandleSelectOnFocus<InputAction>>());
    systems.push_back(
        std::make_unique<ui::ComputeVisualFocusId<InputAction>>());
    systems.push_back(
        std::make_unique<ui::RevealKeyboardFocus<InputAction>>());
    systems.push_back(
    std::make_unique<ui::EndUIContextManager<InputAction>>());
    return systems;
}

template<typename InputAction>
struct UIPluginLayoutBridge : System<> {
    std::vector<std::unique_ptr<SystemBase>> systems =
        make_layout_systems<InputAction>();
    bool should_iterate() const override { return false; }
    void once(float dt) override { run_systems_on_ui_entities(systems, dt); }
};

template<typename InputAction>
struct UIPluginPostLayoutBridge : System<> {
    std::vector<std::unique_ptr<SystemBase>> systems =
        make_post_layout_systems<InputAction>();
    bool should_iterate() const override { return false; }
    void once(float dt) override {
        run_systems_on_ui_entities(systems, dt);
        imm::retire_unbuilt_ui_elements();
        UICollectionHolder::get().collection.cleanup();
        publish_retained_tree<InputAction>();
    }
};

// Bridge system: runs all post-user-code UI update systems on UI collection
// entities.
template<typename InputAction>
struct UIPluginPostUpdateBridge : System<> {
    std::vector<std::unique_ptr<SystemBase>> systems;

    UIPluginPostUpdateBridge() {
        systems = make_layout_systems<InputAction>();
        auto rest = make_post_layout_systems<InputAction>();
        for (auto &s : rest) systems.push_back(std::move(s));
    }

    bool should_iterate() const override { return false; }

    void once(float dt) override {
        run_systems_on_ui_entities(systems, dt);
        // Before cleanup(), which is what actually frees what this marks.
        imm::retire_unbuilt_ui_elements();
        UICollectionHolder::get().collection.cleanup();
        publish_retained_tree<InputAction>();
    }
};

// Bridge system: runs UI render systems on UI collection entities.
template<typename InputAction>
struct UIPluginRenderBridge : System<> {
    std::vector<std::unique_ptr<SystemBase>> systems;

    UIPluginRenderBridge(InputAction toggle_debug, bool use_batched) {
        if (use_batched) {
            systems.push_back(
                std::make_unique<ui::RenderBatched<InputAction>>());
        } else {
            systems.push_back(std::make_unique<ui::RenderImm<InputAction>>());
        }
        systems.push_back(
            std::make_unique<ui::RenderDebugAutoLayoutRoots<InputAction>>(
                toggle_debug));
    }

    bool should_iterate() const override { return false; }

    virtual void once(float dt) override {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        // Clear the visible text registry before each render pass so
        // expect_text only matches text drawn in the current frame.
        if (testing::test_input::detail::test_mode) {
            testing::VisibleTextRegistry::instance().clear();
        }
#endif
        run_systems_on_ui_entities(systems, dt, /*is_render=*/true);
    }
};


// ── The retained-tree input pass ─────────────────────────────────────────
//
// Clear, emit, layout, input resolution and draw were one indivisible frame,
// so a host that wanted to know whether a pointer move had changed anything
// had to rebuild the tree to find out: 1.4855ms of thread CPU and 811
// allocations on Hanabi's idle Home frame, for a mouse crossing empty space.
// The bridges had already split layout from post-layout, but pre-update always
// cleared the children and post-layout always retired and cleaned up, so
// there was no tree left to resolve against.
//
// This resolves pointer and wheel input against the layout the last full
// frame left, and says whether a full frame is owed. It does not clear
// children, emit, lay out, retire or clean up, and it does not draw: a hover
// that changed, a click, a drag, a scroll that moved and a dropdown that
// closed all ask for the frame that rebuilds and shows them. What it saves is
// the callback where nothing changed, which is most of them, and what it buys
// besides is that the click is resolved in the callback it arrived in rather
// than at whatever cadence the host was on.
//
// Pointer and wheel only, deliberately. Keyboard and text always owe a full
// frame -- a tab, a shortcut and a character all change what is drawn -- and
// resolving them here would mean collecting input the full frame would then
// collect again from a backend that still has the edges pending, which is a
// tab that moves twice. Window events owe layout. Drag groups owe a frame
// while a button is down, because they create overlay and spacer entities and
// hide the dragged item, which is tree mutation by another name.
//
//     ui::RetainedInputPass<> retained;
//     // in the frame callback, with the scheduler's dt:
//     const auto result = retained.run(dt);
//     if (result.needs_full_frame)
//         systems.run(result.dt);
//
// Opt-in: a host that never constructs one runs the frame it always did,
// except that a click resolved in post-layout now requests the frame that
// reads it.

struct RetainedInputResult {
    // The systems ran. False when there was nothing to resolve, no valid
    // tree, a delivery already pending, or input only a full frame may take.
    bool ran = false;
    bool needs_full_frame = false;
    // Time since the last full frame this pass sent the host to, which is
    // what that frame should be fed: the scheduler's dt is since the last
    // callback, and several of those may have been retained passes.
    float dt = 0.f;
    input_activity::Snapshot activity;
    std::uint64_t tree_generation = 0;
    EntityID hot_id = -1;
    EntityID focus_id = -1;
    EntityID active_id = -1;
};

template<typename InputAction = DefaultAction>
struct RetainedInputPass {
    std::vector<std::unique_ptr<SystemBase>> systems;
    CloseDropdownOnClickOutside<InputAction> *dropdown = nullptr;
    RevealKeyboardFocus<InputAction> *reveal = nullptr;
    float accumulated_dt = 0.f;

    RetainedInputPass() {
        systems.push_back(std::make_unique<ui::HandleTabbing<InputAction>>());
        systems.push_back(
            std::make_unique<ui::InputExclusivitySystem<InputAction>>());
        systems.push_back(
            std::make_unique<ui::ResolveHitTarget<InputAction>>());
        systems.push_back(
            std::make_unique<ui::HandleScrollbarDrag<InputAction>>());
        systems.push_back(std::make_unique<ui::HandleClicks<InputAction>>());
        systems.push_back(
            std::make_unique<ui::HandleTrayNavigation<InputAction>>());
        systems.push_back(
            std::make_unique<ui::HandleScrollInput<InputAction>>());
        systems.push_back(std::make_unique<ui::SyncScrollViews>());
        auto dropdowns =
            std::make_unique<ui::CloseDropdownOnClickOutside<InputAction>>();
        dropdown = dropdowns.get();
        systems.push_back(std::move(dropdowns));
        systems.push_back(std::make_unique<ui::HandleDrags<InputAction>>());
        systems.push_back(
            std::make_unique<ui::ComputeVisualFocusId<InputAction>>());
        auto revealer =
            std::make_unique<ui::RevealKeyboardFocus<InputAction>>();
        reveal = revealer.get();
        systems.push_back(std::move(revealer));
        systems.push_back(
            std::make_unique<ui::EndUIContextManager<InputAction>>());
    }

    [[nodiscard]] bool available() const {
        const auto *ctx = retained_context<InputAction>();
        return ctx && ctx->retained_tree_valid &&
               !ctx->retained_delivery_pending;
    }

    void invalidate() { invalidate_retained_tree<InputAction>(); }

    RetainedInputResult run(float dt) {
        accumulated_dt += dt;
        RetainedInputResult result;
        result.dt = accumulated_dt;
        auto *ctx = retained_context<InputAction>();
        if (!ctx) {
            result.needs_full_frame = true;
            accumulated_dt = 0.f;
            return result;
        }
        result.tree_generation = ctx->tree_generation;
        result.activity = input::pending_activity();
        result.hot_id = ctx->hot_id;
        result.focus_id = ctx->focus_id;
        result.active_id = ctx->active_id;
        auto owe_a_frame = [&] {
            result.needs_full_frame = true;
            accumulated_dt = 0.f;
            return result;
        };
        if (!ctx->retained_tree_valid || ctx->retained_delivery_pending)
            return owe_a_frame();

        using Bits = input_activity::Bits;
        // Before the mouse is updated, so the full frame still sees every
        // transition this pass declined to take.
        if (result.activity.contains(Bits::Key) ||
            result.activity.contains(Bits::Text) ||
            result.activity.contains(Bits::Window))
            return owe_a_frame();
        const bool mouse_held = input::is_mouse_button_down(0) ||
                                input::is_mouse_button_down(1) ||
                                input::is_mouse_button_down(2);
        if (!result.activity.contains(Bits::Pointer) &&
            !result.activity.contains(Bits::Wheel) && !mouse_held) {
            // A scroll glide still moving is visual work with no input in it.
            return scroll_gliding() ? owe_a_frame() : result;
        }
        if (drag_group_at_risk(mouse_held))
            return owe_a_frame();

        const Observed before = observe(*ctx);
        // Stateful children of our own, told where the last full frame left
        // the world rather than left to guess from their first pass.
        dropdown->prev_mouse_down = ctx->mouse.left_down;
        reveal->previous_focus = ctx->focus_id;
        reveal->previous_visual = ctx->visual_focus_id;

        // The context refresh a full frame does in BeginUIContextManager,
        // minus everything that belongs to a rebuild: render commands, focus
        // order, theme, deferred teardown and the keyboard actions this pass
        // does not take. Actions are cleared rather than left stale, or a tray
        // would repeat last frame's arrow key.
        ctx->dt = dt;
        ctx->last_action = InputAction::None;
        ctx->last_action_modifiers = 0;
        ctx->all_actions.reset();
        ctx->all_actions_repeat.reset();
        ctx->mouse.update(dt, ctx->hot_id);
        ctx->focus_source = FocusSource::Grab;
        if (ctx->mouse.just_pressed)
            ctx->has_interacted = true;
        ctx->prev_hot_id = ctx->hot_id;
        ctx->prev_active_id = ctx->active_id;
        ctx->hot_id = ctx->ROOT;

        run_systems_on_ui_entities(systems, dt);
        result.ran = true;
        result.hot_id = ctx->hot_id;
        result.focus_id = ctx->focus_id;
        result.active_id = ctx->active_id;

        const Observed after = observe(*ctx);
        const auto &mouse = ctx->mouse;
        const bool edges = mouse.just_pressed || mouse.just_released ||
                           mouse.right_just_pressed ||
                           mouse.right_just_released ||
                           mouse.middle_just_pressed ||
                           mouse.middle_just_released;
        if (!edges && before == after && !after.click && !after.drag &&
            !scroll_gliding())
            return result;

        // Something a full frame has to deliver and show. The edges go back
        // for emit, and the fence stops post-layout applying the same press
        // or wheel delta again.
        ctx->retained_mouse_edges = {mouse.just_pressed, mouse.just_released,
                                     mouse.right_just_pressed,
                                     mouse.right_just_released,
                                     mouse.middle_just_pressed,
                                     mouse.middle_just_released};
        ctx->retained_input_resolved = true;
        ctx->retained_delivery_pending = true;
        return owe_a_frame();
    }

   private:
    struct Observed {
        EntityID hot = -1;
        EntityID focus = -1;
        EntityID active = -1;
        EntityID visual = -1;
        std::map<EntityID, std::array<float, 4>> scroll;
        std::map<EntityID, bool> dropdowns;
        std::map<EntityID, int> trays;
        bool click = false;
        bool drag = false;
        bool operator==(const Observed &) const = default;
    };

    static Observed observe(const UIContext<InputAction> &ctx) {
        Observed out;
        out.hot = ctx.hot_id;
        out.focus = ctx.focus_id;
        out.active = ctx.active_id;
        out.visual = ctx.visual_focus_id;
        for (const auto &entity :
             UICollectionHolder::get().collection.get_entities()) {
            if (!entity)
                continue;
            if (entity->has<HasScrollView>()) {
                const auto &s = entity->get<HasScrollView>();
                out.scroll[entity->id] = {s.scroll_offset.x, s.scroll_offset.y,
                                          s.scroll_target.x, s.scroll_target.y};
            }
            if (entity->has<HasDropdownState>())
                out.dropdowns[entity->id] = entity->get<HasDropdownState>().on;
            if (entity->has<HasTray>())
                out.trays[entity->id] = entity->get<HasTray>().selection_index;
            out.click = out.click || (entity->has<HasClickListener>() &&
                                      entity->get<HasClickListener>().down);
            out.drag = out.drag || (entity->has<HasDragListener>() &&
                                    entity->get<HasDragListener>().down);
        }
        return out;
    }

    static bool scroll_gliding() {
        for (const auto &entity :
             UICollectionHolder::get().collection.get_entities()) {
            if (!entity || !entity->has<HasScrollView>())
                continue;
            const auto &s = entity->get<HasScrollView>();
            if (s.scroll_offset.x != s.scroll_target.x ||
                s.scroll_offset.y != s.scroll_target.y)
                return true;
        }
        return false;
    }

    static bool drag_group_at_risk(bool mouse_held) {
        if (const auto *state = EntityHelper::get_singleton_cmp<DragGroupState>();
            state && (state->dragging || state->armed))
            return true;
        if (!mouse_held)
            return false;
        for (const auto &entity :
             UICollectionHolder::get().collection.get_entities())
            if (entity && entity->hasTag(DragTag::Group))
                return true;
        return false;
    }
};

// --- Registration functions ---

template<typename InputAction>
static void enforce_singletons(SystemManager &) {
    // Compile-time validation only. UI singletons live in the UI collection
    // and are accessed via bridge systems, so EnforceSingleton systems
    // (which iterate default collection) are not needed.
    validate_enum_has_value(InputAction, "None", "any unmapped input");
    validate_enum_has_value(InputAction, "WidgetMod",
                            "while held, press WidgetNext to do WidgetBack");
    validate_enum_has_value(InputAction, "WidgetNext",
                            "'tab' forward between ui elements");
    validate_enum_has_value(InputAction, "WidgetBack",
                            "'tab' back between ui elements");
    validate_enum_has_value(InputAction, "WidgetPress", "click on element");
}

template<typename InputAction>
static void register_before_ui_updates(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<ui::UIPluginPreUpdateBridge<InputAction>>());
}

// Custom-loop split: register these two around host systems, not the bridge.
template<typename InputAction>
static void register_layout_systems(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<ui::UIPluginLayoutBridge<InputAction>>());
}

template<typename InputAction>
static void register_post_layout_systems(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<ui::UIPluginPostLayoutBridge<InputAction>>());
    if (!EntityHelper::has_singleton<ui::TooltipState>()) {
        Entity &e = EntityHelper::createPermanentEntity();
        e.addComponent<ui::TooltipState>();
        EntityHelper::registerSingleton<ui::TooltipState>(e);
    }
    sm.register_update_system(
        std::make_unique<ui::UpdateTooltips<InputAction>>());
}

template<typename InputAction>
static void register_after_ui_updates(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<ui::UIPluginPostUpdateBridge<InputAction>>());
    if (!EntityHelper::has_singleton<ui::TooltipState>()) {
        Entity &e = EntityHelper::createPermanentEntity();
        e.addComponent<ui::TooltipState>();
        EntityHelper::registerSingleton<ui::TooltipState>(e);
    }
    sm.register_update_system(
        std::make_unique<ui::UpdateTooltips<InputAction>>());
}

/// setup() with an explicit starting resolution.
template<typename InputAction = DefaultAction, typename... UserSystems>
static Entity &setup_with_resolution(SystemManager &sm,
                                     const window_manager::Resolution &rez,
                                     UserSystems &&...user_systems) {
    Entity &ui_root = init_ui_plugin<InputAction>();

    // RunAutoLayout needs this; init_ui_plugin does not create it. Skip if the
    // app already owns one.
    if (!EntityHelper::has_singleton<
            window_manager::ProvidesCurrentResolution>()) {
        window_manager::add_singleton_components(ui_root, rez, 60);
    }

    register_before_ui_updates<InputAction>(sm);
    // Fold: one register_update_system() call per system, in argument order.
    (sm.register_update_system(std::forward<UserSystems>(user_systems)), ...);
    register_after_ui_updates<InputAction>(sm);
    return ui_root;
}

/// Creates the UI root and registers the update systems in the only order that
/// works, with the caller's systems in between. Misordering these by hand
/// fails silently: the UI runs and never lays out.
///
///     ui::setup<>(systems, std::make_unique<MySystem>());
///
/// Defaults InputAction to DefaultAction. Returns the UI root. The pieces this
/// composes stay public for custom ordering.
template<typename InputAction = DefaultAction, typename... UserSystems>
static Entity &setup(SystemManager &sm, UserSystems &&...user_systems) {
    return setup_with_resolution<InputAction>(
        sm, window_manager::Resolution{1280, 720},
        std::forward<UserSystems>(user_systems)...);
}

template<typename InputAction>
static void register_render_systems(
    SystemManager &sm, InputAction toggle_debug = InputAction::None) {
    sm.register_render_system(
        std::make_unique<ui::UIPluginRenderBridge<InputAction>>(
            toggle_debug, /*use_batched=*/false));
    sm.register_render_system(std::make_unique<ui::RenderTooltip<InputAction>>());
}

template<typename InputAction>
static void register_batched_render_systems(
    SystemManager &sm, InputAction toggle_debug = InputAction::None) {
    sm.register_render_system(
        std::make_unique<ui::UIPluginRenderBridge<InputAction>>(
            toggle_debug, /*use_batched=*/true));
    sm.register_render_system(std::make_unique<ui::RenderTooltip<InputAction>>());
}

template<typename InputAction, typename... UserSystems>
static void register_render_systems_after_ui(
    SystemManager &sm, InputAction toggle_debug, UserSystems &&...user_systems) {
    register_render_systems<InputAction>(sm, toggle_debug);
    (sm.register_render_system(std::forward<UserSystems>(user_systems)), ...);
}

template<typename InputAction, typename... UserSystems>
static void register_batched_render_systems_after_ui(
    SystemManager &sm, InputAction toggle_debug, UserSystems &&...user_systems) {
    register_batched_render_systems<InputAction>(sm, toggle_debug);
    (sm.register_render_system(std::forward<UserSystems>(user_systems)), ...);
}

/// Conventional key bindings for the UI's own actions.
///
/// Entries are matched to the caller's enum *by name*, so an app with extra
/// actions of its own gets the widget/text bindings for free and keeps the
/// rest; names the enum does not have are skipped. `afterhours::keys` values
/// are GLFW/raylib codes, so this is backend-independent.
///
///     auto m = ui::default_keymap<MyAction>();
///     m[(int)MyAction::Jump] = {keys::SPACE};   // add your own on top
template<typename InputAction>
static input::ProvidesInputMapping::GameMapping default_keymap() {
    using KeyChord = input::KeyChord;
    input::ProvidesInputMapping::GameMapping mapping;

    auto bind = [&mapping](std::string_view name, input::ValidInputs inputs) {
        if (auto value = magic_enum::enum_cast<InputAction>(name))
            mapping[static_cast<int>(*value)] = std::move(inputs);
    };

    // Focus movement. WidgetMod is held, not tapped: holding it turns
    // WidgetNext into WidgetBack, which is how Shift+Tab reverses.
    bind("WidgetMod", {keys::LEFT_SHIFT, keys::RIGHT_SHIFT});
    bind("WidgetNext", {keys::TAB});
    bind("WidgetBack", {keys::BACKSPACE});
    bind("WidgetPress", {keys::ENTER, keys::SPACE});
    bind("WidgetUp", {keys::UP});
    bind("WidgetDown", {keys::DOWN});
    bind("WidgetLeft", {keys::LEFT});
    bind("WidgetRight", {keys::RIGHT});
    bind("MenuBack", {keys::ESCAPE});

    // Text editing. BACKSPACE is deliberately double-bound with WidgetBack
    // above: the text systems only consume it while a field has focus.
    //
    // Chords follow the platform, not both at once: binding Cmd and Ctrl for
    // everything made macOS word ops fire on Cmd (where Cmd+Left is line
    // start, not word left) and gave Windows a Super key it does not have.
    // macOS follows NSText: clipboard/undo/select-all on Cmd, word ops on
    // Option, line motion on Cmd+arrows and Ctrl+A/E, delete-to-line-start
    // on Cmd+Backspace, delete-to-line-end on Ctrl+K. Elsewhere the same
    // surface is Ctrl-based, word ops included, with Ctrl+Shift+Backspace
    // for delete-to-line-start; delete-to-line-end has no convention there
    // and stays unbound (the action and EditCommand still work).
    constexpr uint8_t SHIFT = KeyChord::MOD_SHIFT;
#if defined(__APPLE__)
    constexpr uint8_t PRIMARY = KeyChord::MOD_SUPER;
    constexpr uint8_t WORD = KeyChord::MOD_ALT;
#else
    constexpr uint8_t PRIMARY = KeyChord::MOD_CTRL;
    constexpr uint8_t WORD = KeyChord::MOD_CTRL;
#endif
    auto bind_primary = [&bind](std::string_view name, int key) {
        bind(name, {KeyChord{key, PRIMARY}});
    };
    auto bind_word = [&bind](std::string_view name, int key) {
        bind(name, {KeyChord{key, WORD}});
    };
    bind("TextBackspace", {keys::BACKSPACE});
    bind("TextDelete", {keys::DELETE_KEY});
    bind_primary("TextCopy", keys::C);
    bind_primary("TextCut", keys::X);
    bind_primary("TextPaste", keys::V);
    bind_primary("TextUndo", keys::Z);
    bind_primary("TextSelectAll", keys::A);
    bind_word("TextDeleteWordBack", keys::BACKSPACE);
    bind_word("TextDeleteWordForward", keys::DELETE_KEY);
    bind_word("TextWordLeft", keys::LEFT);
    bind_word("TextWordRight", keys::RIGHT);
    bind("TextSelectLeft", {KeyChord{keys::LEFT, SHIFT}});
    bind("TextSelectRight", {KeyChord{keys::RIGHT, SHIFT}});
#if defined(__APPLE__)
    bind("TextHome", {keys::HOME,
                      KeyChord{keys::LEFT, KeyChord::MOD_SUPER},
                      KeyChord{keys::A, KeyChord::MOD_CTRL}});
    bind("TextEnd", {keys::END,
                     KeyChord{keys::RIGHT, KeyChord::MOD_SUPER},
                     KeyChord{keys::E, KeyChord::MOD_CTRL}});
    bind("TextDeleteLineBack",
         {KeyChord{keys::BACKSPACE, KeyChord::MOD_SUPER}});
    bind("TextDeleteLineForward", {KeyChord{keys::K, KeyChord::MOD_CTRL}});
    bind("TextRedo", {KeyChord{keys::Z, static_cast<uint8_t>(PRIMARY | SHIFT)}});
#else
    bind("TextHome", {keys::HOME});
    bind("TextEnd", {keys::END});
    bind("TextDeleteLineBack",
         {KeyChord{keys::BACKSPACE,
                   static_cast<uint8_t>(KeyChord::MOD_CTRL | SHIFT)}});
    bind("TextRedo", {KeyChord{keys::Z, static_cast<uint8_t>(PRIMARY | SHIFT)},
                      KeyChord{keys::Y, PRIMARY}});
#endif

    return mapping;
}

// NOTE: raylib-only. The body uses raylib's render-texture API
// (render_texture.texture / draw_texture_pro); the Metal/sokol backend drives
// its own frame loop (see floatinghotel main.cpp), so run() is not built there.
#if defined(AFTER_HOURS_USE_RAYLIB)
/// Opens a window, wires input + UI, and runs the frame loop until the window
/// closes. Returns a main()-style exit code.
///
///     int main() { return ui::run<>({.title = "hello"},
///                                   std::make_unique<MySystem>()); }
///
/// This is the whole-app convenience path. Anything it decides for you --
/// keymap, resolution singleton, clear color, system order -- is reachable
/// piecemeal via graphics::init + default_keymap + setup + the loop below.
template<typename InputAction = DefaultAction, typename... UserSystems>
static int run(const graphics::Config &cfg, UserSystems &&...user_systems) {
    if (!graphics::init(cfg)) {
        log_error("graphics::init failed; cannot run");
        return 1;
    }

    // Skipped if the app already made one, same as the resolution singleton in
    // setup_with_resolution.
    if (!EntityHelper::has_singleton<input::InputCollector>()) {
        input::add_singleton_components(EntityHelper::createEntity(),
                                        default_keymap<InputAction>());
    }

    SystemManager systems;
    // Input must tick before the UI reads the collector this frame.
    input::register_update_systems(systems);
    setup_with_resolution<InputAction>(
        systems, window_manager::Resolution{cfg.width, cfg.height},
        std::forward<UserSystems>(user_systems)...);
    register_render_systems<InputAction>(systems);

    while (!graphics::window_should_close()) {
        graphics::begin_frame();
        // ThemeDefaults, not ctx.theme: BeginUIContextManager overwrites the
        // context's copy from it every frame, so this is the durable one.
        graphics::clear_background(imm::ThemeDefaults::get().theme.background);
        systems.run(graphics::get_frame_time());
        graphics::end_frame();

        // begin_frame/end_frame only bind and unbind an offscreen render
        // texture -- nothing reaches the window without this. Skipping it does
        // not just leave the window blank: raylib ticks its frame timer and
        // polls input inside end_drawing, so GetFrameTime stays 0, the fps cap
        // never applies, and no input arrives.
        graphics::begin_drawing();
        auto &render_texture = graphics::get_render_texture();
        // Negative source height flips it: render textures are bottom-up.
        draw_texture_pro(
            render_texture.texture,
            RectangleType{0, 0,
                          static_cast<float>(render_texture.texture.width),
                          -static_cast<float>(render_texture.texture.height)},
            RectangleType{0, 0,
                          static_cast<float>(graphics::get_screen_width()),
                          static_cast<float>(graphics::get_screen_height())},
            Vector2Type{0, 0}, 0.f, colors::UI_WHITE);
        graphics::end_drawing();
    }

    graphics::shutdown();
    return 0;
}
#endif

}  // namespace ui

}  // namespace afterhours
