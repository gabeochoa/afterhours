#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/entity_query.h"
#include "../core/system.h"
#include "../developer.h"
#include "../drawing_helpers.h"
#include "animation/instant.h"
#include "color.h"
#include "ui/element_result.h"
#include "ui/imm_components.h"
#include "ui/rendering.h"
#include "ui/text_measure.h"
#include "ui/theme.h"
#include "window_manager.h"

namespace afterhours {

struct toast : developer::Plugin {
    enum class Level { Info, Success, Warning, Error, Custom };
    enum class Position { TopLeft, TopRight, BottomLeft, BottomRight, BottomCenter };
    static inline Position position = Position::BottomCenter;

    // Resolution-scaled sizes (designed for 720p, scales proportionally)
    static inline ui::Size WIDTH = ui::h720(340.0f);
    static inline ui::Size HEIGHT = ui::h720(48.0f);
    static inline ui::Size PADDING = ui::h720(14.0f);
    static inline ui::Size TOAST_GAP = ui::h720(8.0f);
    // TODO: let apps configure MAX_VISIBLE like WIDTH/HEIGHT/position
    static inline int MAX_VISIBLE = 3;

    // Helper to resolve a Size to actual pixels given screen dimensions
    static float resolve_size(const ui::Size &size, int screen_w,
                              int screen_h) {
        switch (size.dim) {
            case ui::Dim::Pixels:
                return size.value;
            case ui::Dim::ScreenPercent:
                // Use height for vertical scaling (h720 pattern)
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

    // Root container for all toasts - singleton
    struct ToastRoot : BaseComponent {
        EntityID entity_id = -1;
    };

    // Component attached to individual toast entities
    struct Toast : BaseComponent {
        std::string message;
        Level level = Level::Info;
        Color custom_color = {100, 100, 100, 255};
        float duration = 3.0f;
        float elapsed = 0.0f;
        bool dismissed = false;
        bool hovered = false;

        Toast() = default;
        Toast(Level lvl, float dur, Color color = {100, 100, 100, 255})
            : level(lvl), custom_color(color), duration(dur) {}

        [[nodiscard]] float progress() const {
            if (duration <= 0.0f) return 0.0f;
            return 1.0f - std::clamp(elapsed / duration, 0.0f, 1.0f);
        }

        [[nodiscard]] bool is_expired() const {
            return dismissed || elapsed >= duration;
        }

        void dismiss() { dismissed = true; }
    };

    struct detail {
        [[nodiscard]] static float ease_out_expo(float t) {
            return t >= 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * t);
        }

        // Only warnings/errors get a text prefix; info/success stay clean.
        [[nodiscard]] static std::string icon_for_level(Level level) {
            switch (level) {
                case Level::Warning:
                    return "[!]";
                case Level::Error:
                    return "[X]";
                case Level::Success:
                case Level::Custom:
                case Level::Info:
                default:
                    return "";
            }
        }

        static void init_singleton(Entity &singleton) {
            Entity &root_entity = EntityHelper::createEntity();
            root_entity.addComponent<ui::UIComponent>(root_entity.id);
            root_entity.get<ui::UIComponent>().make_absolute();

            singleton.addComponent<ToastRoot>();
            singleton.get<ToastRoot>().entity_id = root_entity.id;
            EntityHelper::registerSingleton<ToastRoot>(singleton);
        }

        static float wrapped_height(const std::string &text, float width_px,
                                    float min_height, const std::string &font,
                                    float font_px, float inset_x,
                                    float inset_y) {
            if (text.empty() || width_px <= 2.f * inset_x || font_px <= 0.f)
                return min_height;
            const auto m = ui::measure_text_wrapped(
                text, width_px - 2.f * inset_x, font, font_px);
            if (m.line_count <= 1) return min_height;
            return std::max(min_height,
                            m.height + 2.f * inset_y + inset_x);
        }

        static ui::imm::ElementResult create_simple_toast(
            ui::UIContextCore &ctx, const std::string &msg,
            Level level, float duration,
            Color custom_color = {100, 100, 100, 255});
        static void layout_toasts(ui::UIContextCore *ctx);
    };

    // Get the toast root entity (for custom toast composition)
    static Entity &get_root() {
        auto *root = EntityHelper::get_singleton_cmp<ToastRoot>();
        if (root && root->entity_id >= 0) {
            auto opt = EntityHelper::getEntityForID(root->entity_id);
            if (opt.has_value()) {
                return opt.asE();
            }
        }
        throw std::runtime_error(
            "Toast root not initialized. Call "
            "toast::add_singleton_components() first.");
    }

    // Create a toast as an independent entity (not part of IMM lifecycle)
    // Returns ElementResult where result is true when toast is visible
    // Note: Toasts are created once and managed by ToastUpdateSystem, they
    // don't follow the IMM pattern of being recreated every frame.
    static ui::imm::ElementResult schedule(
        ui::UIContextCore &ctx, Level level = Level::Info,
        float duration = 3.0f, Color custom_color = {100, 100, 100, 255});

    static ui::imm::ElementResult send_info(ui::imm::HasUIContext auto &ctx,
                                            const std::string &msg,
                                            float duration = 3.0f) {
        return detail::create_simple_toast(ctx, msg, Level::Info, duration);
    }

    static ui::imm::ElementResult send_success(ui::imm::HasUIContext auto &ctx,
                                               const std::string &msg,
                                               float duration = 3.0f) {
        return detail::create_simple_toast(ctx, msg, Level::Success, duration);
    }

    static ui::imm::ElementResult send_warning(ui::imm::HasUIContext auto &ctx,
                                               const std::string &msg,
                                               float duration = 5.0f) {
        return detail::create_simple_toast(ctx, msg, Level::Warning, duration);
    }

    static ui::imm::ElementResult send_error(ui::imm::HasUIContext auto &ctx,
                                             const std::string &msg,
                                             float duration = 7.0f) {
        return detail::create_simple_toast(ctx, msg, Level::Error, duration);
    }

    static ui::imm::ElementResult send_custom(ui::imm::HasUIContext auto &ctx,
                                              const std::string &msg,
                                              Color color,
                                              float duration = 3.0f) {
        return detail::create_simple_toast(ctx, msg, Level::Custom, duration,
                                           color);
    }

    struct ToastUpdateSystem : System<Toast> {
        void for_each_with(Entity &entity, Toast &t, float dt) override {
            if (!t.hovered) t.elapsed += dt;
            if (t.is_expired()) {
                entity.cleanup = true;
            }
        }
    };

    template<typename InputAction>
    struct ToastLayoutSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float) override {
            detail::layout_toasts(
                EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>());
        }
    };

    static void add_singleton_components(Entity &singleton) {
        detail::init_singleton(singleton);
    }

    static void enforce_singletons(SystemManager &) {
        // Create singleton immediately if it doesn't exist
        if (EntityHelper::has_singleton<ToastRoot>()) return;
        Entity &singleton = EntityHelper::createEntity();
        detail::init_singleton(singleton);
    }

    static void register_update_systems(SystemManager &sm) {
        sm.register_update_system(std::make_unique<ToastUpdateSystem>());
    }

    template<typename InputAction>
    static void register_layout_systems(SystemManager &sm) {
        sm.register_render_system(
            std::make_unique<ToastLayoutSystem<InputAction>>());
    }
};

template <typename InputAction> struct ToastPlugin {
    void install(PluginContext &ctx) const {
        auto &root = ctx.ensure_singleton<toast::ToastRoot>();
        if (root.entity_id < 0) {
            Entity &root_entity = ctx.collection.createEntity();
            root_entity.addComponent<ui::UIComponent>(root_entity.id);
            root_entity.get<ui::UIComponent>().make_absolute();
            root.entity_id = root_entity.id;
            ctx.collection.merge_entity_arrays();
        }
        ctx.add_system(Stage::Update,
                       std::make_unique<toast::ToastUpdateSystem>());
        ctx.add_system(Stage::PreRender,
                       std::make_unique<toast::ToastLayoutSystem<InputAction>>());
    }
};

// Compile-time verification that toast satisfies the PluginCore concept
static_assert(developer::PluginCore<toast>,
              "toast must implement the core plugin interface");

}  // namespace afterhours

#ifndef AH_COMPILED
#include "toast_impl.h"
#endif
