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

// Shared present/dismiss path for full-screen screens (menu, pause,
// loading): presence fade, an input gate for everything outside the screen,
// and focus restore on dismiss, without modal's centered panel or stack.
// Screens keep their own layout: add imm children to the returned
// container, or gate hand-drawn passes on the result and
// presentation::presence_of(ent).
//
// Keep calling host() every frame until it returns false once. That
// includes the frames after `open` flips false: host() is what advances
// the exit, and the single false return is the frame the screen finished
// hiding, the input gate came off, and focus restore was attempted.
// Stopping mid-exit leaks all of it: the gate stays registered so the
// background stays dead, the screen keeps its last mid-fade opacity and
// never gains ShouldHide, an opted-in backdrop stays up, and focus is
// never handed back. Once host() has returned false once, stopping is
// fine until the screen opens again. Motion itself is advanced by the
// usual AdvanceTracks system; host() only reads the presence track, so
// a missing AdvanceTracks stalls the fade (and therefore the exit) in
// exactly the same leaked state.
//
// Focus is captured with UIContext::capture_focus() when the screen
// opens and restored with restore_focus() when it finishes closing, the
// same generation-checked EntityHandle path modal uses. A trigger that
// was destroyed, had its id recycled, is hidden, or no longer takes
// focus makes restore a no-op (focus falls back to ROOT) instead of
// landing on the wrong control. Reopening during the exit fade keeps
// the original capture; it does not recapture whatever holds focus
// mid-exit.
//
// Backdrop: none by default, by design. A full-screen screen paints its
// own background, and an opaque one hides the gated background anyway,
// so a forced dim would only fight the screen's own art. Screens that
// are transparent or partial opt in with Config::with_backdrop(): a
// full-screen dim under the screen content that fades with presence, so
// gated background controls stop looking live. The backdrop itself
// takes no input; the gate is what blocks the background, with or
// without a backdrop. Emit host() after the background content it
// covers, as with any presented layer. The screen container itself is
// in-flow at 100%x100% of its parent, so overlaying a background means
// that background (or the host's parent slot) is positioned as an
// underlay; the backdrop paints at the layout root regardless.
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

        // Always resolve the backdrop entity so a finished or unconfigured
        // presentation can hide a backdrop an earlier one left up.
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
        // With a backdrop the screen subtree sits one layer over it (and
        // over default-layer background content); without one the screen
        // keeps the default layer it always had. Modal (1000) still
        // presents over a presentation screen either way.
        if (show_backdrop) screen_config.with_render_layer(2);
        auto result = div(ctx, ep_pair, screen_config);
        entity.template addComponentIfMissing<HasOpacity>().value *= presence_value;
        return result;
    }
};

}
