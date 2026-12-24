#pragma once

#include <optional>
#include <string>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/entity_query.h"
#include "animation.h"
#include "ui/element_result.h"
#include "ui/imm_components.h"

namespace afterhours {

// Call every frame until false once; stopping mid-exit leaks gate/opacity/backdrop/focus.
// AdvanceTracks must run or fade stalls in that state.
// Destroyed/recycled/hidden/unfocusable trigger restores ROOT; reopen keeps capture.
// No backdrop default. Emit after background; screen is in-flow 100%, backdrop layout-root.
struct presentation {
    struct Config {
        std::optional<motion::Mode> enter_motion;
        std::optional<motion::Mode> exit_motion;
        std::optional<Color> backdrop_color;
        Config &with_motion(motion::Mode enter, motion::Mode exit) {
            enter_motion = std::move(enter);
            exit_motion = std::move(exit);
            return *this;
        }
        Config &with_backdrop(Color color = {0, 0, 0, 128}) {
            backdrop_color = color;
            return *this;
        }
    };

    struct Presentation : BaseComponent {
        enum struct Phase { Hidden, Entering, Visible, Exiting };
        Phase phase = Phase::Hidden;
        bool was_open_last_frame = false;
        std::optional<motion::Mode> exit_motion;
        std::optional<Color> backdrop_color;
        EntityHandle previously_focused_element = EntityHandle::invalid();
        bool presenting() const { return phase != Phase::Hidden; }
        bool exiting() const { return phase == Phase::Exiting; }
    };

    static constexpr size_t kTrack = 900;

    static bool in_tree(EntityID root_id, EntityID search_id) {
        for (int depth = 0; depth < 64 && search_id != -1; ++depth) {
            if (root_id == search_id) return true;
            auto opt = ui::UICollectionHolder::getEntityForID(search_id);
            if (!opt.valid() || !opt->has<ui::UIComponent>()) return false;
            search_id = opt->get<ui::UIComponent>().parent;
        }
        return false;
    }

    static std::string gate_name(EntityID id) {
        return "presentation:" + std::to_string(id);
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

    static float presence_of(Entity &entity) {
        if (!entity.has<motion::HasTracks>()) return 1.f;
        auto &track = entity.get<motion::HasTracks>().track<float>(kTrack);
        return track.started() ? track.value() : 1.f;
    }

    static ui::imm::ElementResult host(ui::imm::HasUIContext auto &ctx,
                                       ui::imm::EntityParent ep_pair,
                                       bool &open, Config config = {}) {
        using namespace ui;
        using namespace ui::imm;
        auto [entity, parent] = deref(ep_pair);
        Presentation &p = entity.template addComponentIfMissing<Presentation>();
        auto &presence = entity.template addComponentIfMissing<motion::HasTracks>()
                             .template track<float>(kTrack);

        const auto finish_close = [&] {
            ctx.remove_input_gate(gate_name(entity.id));
            if (ctx.focus_id == ctx.ROOT || in_tree(entity.id, ctx.focus_id)) {
                if (!ctx.restore_focus(p.previously_focused_element))
                    ctx.focus_id = ctx.ROOT;
            }
            p.previously_focused_element = EntityHandle::invalid();
            p.phase = Presentation::Phase::Hidden;
        };
        const auto sync_gate = [&] {
            const bool exiting = p.exiting();
            const EntityID self = entity.id;
            ctx.add_input_gate(gate_name(self), [self, exiting](EntityID id) {
                return id == -1 || (!exiting && in_tree(self, id));
            });
            if (!in_tree(self, ctx.focus_id)) ctx.focus_id = ctx.ROOT;
            if (!in_tree(self, ctx.hot_id)) ctx.hot_id = ctx.ROOT;
            if (!in_tree(self, ctx.active_id)) ctx.active_id = ctx.ROOT;
        };

        if (open && !p.was_open_last_frame) {
            if (!p.exiting()) {
                p.previously_focused_element = ctx.capture_focus();
                p.exit_motion = config.exit_motion;
                p.backdrop_color = config.backdrop_color;
                if (config.enter_motion.has_value() && !motion::is_instant())
                    presence.from(0.f).to(1.f, *config.enter_motion);
                else
                    presence.from(1.f);
            } else {
                presence.to(1.f, config.enter_motion.value_or(
                                     motion::Spring::smooth()));
            }
            p.phase = Presentation::Phase::Entering;
            sync_gate();
        } else if (!open && p.was_open_last_frame) {
            if (p.exit_motion.has_value() && !motion::is_instant()) {
                p.phase = Presentation::Phase::Exiting;
                presence.to(0.f, *p.exit_motion);
                sync_gate();
            } else {
                finish_close();
            }
        }
        if (p.phase == Presentation::Phase::Entering && !presence.active())
            p.phase = Presentation::Phase::Visible;
        if (p.exiting() && !presence.active()) finish_close();
        p.was_open_last_frame = open;

        // Resolve always so earlier backdrop can hide.
        auto &overlay_root = layout_root(parent);
        auto backdrop_ep = mk(overlay_root, entity.id + 1000000);
        auto [backdrop_entity, backdrop_parent] = deref(backdrop_ep);
        const bool show_backdrop = p.presenting() && p.backdrop_color.has_value();
        backdrop_entity.template toggleComponent<ShouldHide>(!show_backdrop);

        entity.template toggleComponent<ShouldHide>(!p.presenting());
        if (!p.presenting()) return {false, entity};

        const float presence_value = presence_of(entity);
        if (show_backdrop) {
            auto *res = EntityHelper::get_singleton_cmp<
                window_manager::ProvidesCurrentResolution>();
            const float screen_w = res ? static_cast<float>(res->current_resolution.width)
                                       : static_cast<float>(ctx.screen_width);
            const float screen_h = res ? static_cast<float>(res->current_resolution.height)
                                       : static_cast<float>(ctx.screen_height);
            auto backdrop_visual =
                div(ctx, backdrop_ep,
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(screen_w), pixels(screen_h)})
                        .with_absolute_position()
                        .with_corner_radius(0.f)
                        .with_custom_background(*p.backdrop_color)
                        .with_render_layer(1)
                        .with_debug_name("presentation_backdrop"));
            backdrop_visual.cmp().computed_rel[Axis::X] = 0;
            backdrop_visual.cmp().computed_rel[Axis::Y] = 0;
            backdrop_entity.template addComponentIfMissing<HasOpacity>().value *= presence_value;
        }

        auto screen_config = ComponentConfig{}
            .with_size(ComponentSize{percent(1.0f), percent(1.0f)})
            .with_debug_name("presentation");
        // Backdrop raises screen one layer; modal still above.
        if (show_backdrop) screen_config.with_render_layer(2);
        auto result = div(ctx, ep_pair, screen_config);
        entity.template addComponentIfMissing<HasOpacity>().value *= presence_value;
        return result;
    }
};

}
