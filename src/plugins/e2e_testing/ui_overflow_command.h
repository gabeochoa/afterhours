#pragma once

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

#include "../../font_helper.h"
#include "../ui/components.h"
#include "../ui/ui_collection.h"
#include "../ui/ui_core_components.h"
#include "command_handlers.h"

namespace afterhours {
namespace testing {

struct HandleAssertNoOverflowCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        // Old name keeps its meaning; parents added.
        const bool check_parents = cmd.is("assert_within_parents");
        if (cmd.is_consumed() ||
            (!cmd.is("assert_no_overflow") && !check_parents))
            return;
        if (render_checkpoint_pending(cmd)) return;

        auto [vw, vh] = e2e_screen_size();
        // Tolerance scales with grid unit.
        const float e2e_grid_unit = std::max(
            1.f, std::round(4.f * (static_cast<float>(vh) / 720.f)));
        const float TOLERANCE = e2e_grid_unit;
        constexpr float TEXT_TOLERANCE =
            4.0f;

        auto *font_mgr = EntityHelper::get_singleton_cmp<ui::FontManager>();

        // No force_merge: completed layout only.
        auto &ui_coll = ui::UICollectionHolder::get().collection;
        auto all_ui =
            EntityQuery(ui_coll).whereHasComponent<ui::UIComponent>().gen();

        std::vector<std::string> violations;
        for (Entity &entity : all_ui) {
            auto &cmp = entity.get<ui::UIComponent>();
            if (!cmp.was_rendered_to_screen || cmp.should_hide) continue;
            auto rect = cmp.rect();
            if (rect.width < 1.0f || rect.height < 1.0f) continue;
            // -1 = not laid out yet.
            if (cmp.computed[ui::Axis::X] < 0 || cmp.computed[ui::Axis::Y] < 0)
                continue;

            // Inside a scroller: off-screen by design.
            bool inside_scroller = false;
            for (int pid = cmp.parent; pid >= 0;) {
                OptEntity anc = ui::UICollectionHolder::getEntityForID(pid);
                if (!anc.valid() || !anc.asE().has<ui::UIComponent>()) break;
                Entity &ae = anc.asE();
                if (ae.has<ui::HasScrollView>() ||
                    ae.has<ui::HasClipChildren>()) {
                    inside_scroller = true;
                    break;
                }
                pid = ae.get<ui::UIComponent>().parent;
            }

            bool rect_out = !inside_scroller &&
                            ((rect.x < -TOLERANCE) || (rect.y < -TOLERANCE) ||
                             (rect.x + rect.width > vw + TOLERANCE) ||
                             (rect.y + rect.height > vh + TOLERANCE));

            // Skip scrolling/clipping, absolute, root.
            bool parent_out = false;
            std::string parent_detail;
            if (check_parents && !rect_out && !cmp.absolute && cmp.parent >= 0) {
                OptEntity parent_opt =
                    ui::UICollectionHolder::getEntityForID(cmp.parent);
                if (parent_opt.valid() &&
                    parent_opt.asE().has<ui::UIComponent>()) {
                    Entity &pe = parent_opt.asE();
                    auto &pc = pe.get<ui::UIComponent>();
                    const bool parent_contains_overflow =
                        pe.has<ui::HasScrollView>() ||
                        pe.has<ui::HasClipChildren>();
                    auto pr = pc.rect();
                    if (!parent_contains_overflow && pr.width >= 1.f &&
                        pr.height >= 1.f) {
                        const float l = pr.x + pc.computed_padd[ui::Axis::left];
                        const float t = pr.y + pc.computed_padd[ui::Axis::top];
                        const float r = pr.x + pr.width -
                                        pc.computed_padd[ui::Axis::right];
                        const float b = pr.y + pr.height -
                                        pc.computed_padd[ui::Axis::bottom];
                        // Two grid units: snapping, not overflow.
                        const float PARENT_TOLERANCE = 2.f * e2e_grid_unit;
                        if (rect.x < l - PARENT_TOLERANCE ||
                            rect.y < t - PARENT_TOLERANCE ||
                            rect.x + rect.width > r + PARENT_TOLERANCE ||
                            rect.y + rect.height > b + PARENT_TOLERANCE) {
                            parent_out = true;
                            parent_detail = std::format(
                                " (outside parent content box "
                                "{:.0f},{:.0f} {:.0f}x{:.0f})",
                                l, t, r - l, b - t);
                        }
                    }
                }
            }

            // Skip origin-stale and ellipsis.
            bool text_truncated = false;
            std::string text_detail;
            if (entity.has<ui::HasLabel>() && font_mgr &&
                entity.get<ui::HasLabel>().text_overflow !=
                    ui::TextOverflow::Ellipsis &&
                (rect.x > 0.5f || rect.y > 0.5f)) {
                auto &label = entity.get<ui::HasLabel>();
                if (!label.label.empty() && label.label.length() > 1) {
                    std::string fname = cmp.font_name;
                    if (fname == ui::UIComponent::UNSET_FONT ||
                        fname == ui::UIComponent::DEFAULT_FONT) {
                        fname = font_mgr->active_font;
                    }
                    if (font_mgr->fonts.contains(fname)) {
                        Font font = font_mgr->fonts.at(fname);
                        float font_size = cmp.font_size.value;
                        if (font_size < 1.0f) font_size = 14.0f;

                        // Wrapped: only a single word can fail.
                        const bool wraps = label.text_overflow ==
                                           ui::TextOverflow::Wrap;
                        Vector2Type text_sz{};
                        if (wraps) {
                            std::istringstream words(label.label);
                            std::string word;
                            while (words >> word) {
                                auto w = measure_text(font, word.c_str(),
                                                      font_size, 1.0f);
                                text_sz.x = std::max(text_sz.x, w.x);
                            }
                        } else {
                            text_sz = measure_text(font, label.label.c_str(),
                                                   font_size, 1.0f);
                        }
                        // Squeeze is measurement.
                        text_sz.x *= label.effects().scale_x();

                        if (text_sz.x > rect.width + TEXT_TOLERANCE) {
                            text_truncated = true;
                            std::string label_preview =
                                label.label.length() > 25
                                    ? label.label.substr(0, 25) + "..."
                                    : label.label;
                            text_detail = std::format(
                                " (text \"{}\" needs {:.0f}px but "
                                "container is {:.0f}px wide)",
                                label_preview, text_sz.x, rect.width);
                        }
                    }
                }
            }

            if (!rect_out && !parent_out && !text_truncated) continue;

            std::string name;
            if (entity.has<ui::UIComponentDebug>()) {
                name = entity.get<ui::UIComponentDebug>().name();
            } else if (entity.has<ui::HasLabel>()) {
                name = "\"" + entity.get<ui::HasLabel>().label + "\"";
            } else {
                name = "entity_" + std::to_string(entity.id);
            }

            const char *reason =
                rect_out ? "RECT" : (parent_out ? "PARENT" : "TEXT");
            violations.push_back(std::format(
                "  [{}] {} at ({:.0f},{:.0f}) size {:.0f}x{:.0f}{}{}", reason,
                name, rect.x, rect.y, rect.width, rect.height, parent_detail,
                text_detail));
        }

        if (!violations.empty()) {
            std::string msg = std::format(
                "{}: {} violation(s) at {:.0f}x{:.0f}:\n", cmd.name,
                violations.size(), vw, vh);
            for (auto &v : violations) msg += v + "\n";
            cmd.fail(msg);
        } else {
            cmd.consume();
        }
    }
};

}
}
