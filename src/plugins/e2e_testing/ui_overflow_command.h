// E2E Testing Framework - the one built-in command that reads the UI tree
//
// assert_no_overflow walks rendered elements and measures their labels, so
// it needs components and a font. Everything else in command_handlers.h is
// keys, clicks, waits, and text a renderer already reported, and a
// script-only runner should not parse the UI for this one walk.
// e2e_testing.h includes this and registers it with the builtins, as before.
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

// Handle 'assert_no_overflow' command - checks that all rendered UI elements
// fit within the current viewport AND that text content fits its containers.
// Checks three things:
//   1. Element rects within viewport bounds
//   2. Text content fits its containing element (no truncation)
//   3. Text content doesn't extend past viewport (if element is near edge)
// Fails with a list of violating elements.
struct HandleAssertNoOverflowCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        // Two names, one walk. assert_no_overflow keeps meaning what it has
        // always meant, the viewport and text checks, because changing that
        // silently changes every script in every project that calls it.
        // assert_within_parents adds the containment question, which is the
        // one the older name sounds like it answers and does not.
        const bool check_parents = cmd.is("assert_within_parents");
        if (cmd.is_consumed() ||
            (!cmd.is("assert_no_overflow") && !check_parents))
            return;
        if (render_checkpoint_pending(cmd)) return;

        auto [vw, vh] = e2e_screen_size();
        // Same reason the parent tolerance scales: a full-width element snaps
        // up to the grid and can sit a unit past the edge with nothing wrong,
        // and the unit grows with screen height. A fixed 2px meant the check
        // got stricter the larger the window.
        const float e2e_grid_unit = std::max(
            1.f, std::round(4.f * (static_cast<float>(vh) / 720.f)));
        const float TOLERANCE = e2e_grid_unit;
        constexpr float TEXT_TOLERANCE =
            4.0f;  // extra tolerance for text fitting

        auto *font_mgr = EntityHelper::get_singleton_cmp<ui::FontManager>();

        // Don't use force_merge: only check entities that completed layout
        // pipeline
        auto &ui_coll = ui::UICollectionHolder::get().collection;
        auto all_ui =
            EntityQuery(ui_coll).whereHasComponent<ui::UIComponent>().gen();

        std::vector<std::string> violations;
        for (Entity &entity : all_ui) {
            auto &cmp = entity.get<ui::UIComponent>();
            if (!cmp.was_rendered_to_screen || cmp.should_hide) continue;
            auto rect = cmp.rect();
            if (rect.width < 1.0f || rect.height < 1.0f) continue;
            // Skip elements that haven't been laid out yet (default computed =
            // -1)
            if (cmp.computed[ui::Axis::X] < 0 || cmp.computed[ui::Axis::Y] < 0)
                continue;

            // Anything inside a scroller is off-screen by design as soon as
            // it is scrolled past, so the viewport question does not apply to
            // it. The parent check below skips a scrolling parent for the same
            // reason, but only the immediate one: a row nested three deep in a
            // scroll view still has to be measured against something.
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

            // --- Check 1: element rect outside viewport ---
            bool rect_out = !inside_scroller &&
                            ((rect.x < -TOLERANCE) || (rect.y < -TOLERANCE) ||
                             (rect.x + rect.width > vw + TOLERANCE) ||
                             (rect.y + rect.height > vh + TOLERANCE));

            // --- Check 1b: element outside its PARENT's content box ---
            // The viewport check above answers "is it on screen", which is not
            // the question the command's name asks. A row overflowing a panel
            // in the middle of the screen passed it. On a real report of
            // "many buttons are going outside the bounds" the viewport check
            // named 1 of 55.
            //
            // Overflow is legitimate in three places, so they are skipped
            // rather than reported: a scrolling or clipping parent (that is
            // what scrolling is), an absolutely positioned child (menus and
            // popovers are placed outside their parent on purpose), and the
            // root, which has no parent to be inside of.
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
                        // Looser than the viewport check on purpose, and it
                        // has to scale. Sizes and positions snap to the grid;
                        // padding does not, so the content box is off-grid
                        // while the child in it is on-grid, and the child can
                        // sit up to a grid unit past the edge with nothing
                        // wrong. Size and position round separately, and again
                        // at each level of nesting, so the budget is two units.
                        //
                        // The unit scales with screen height, so a fixed 4px
                        // was right at 720p and too tight at 1080p, where it
                        // called 124 roundings across 22 screens overflow.
                        // That also means overflow smaller than two units does
                        // not get reported here.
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

            // --- Check 2: text truncation (text wider than container) ---
            // Skip text check for elements at origin (0,0) - likely
            // stale/unprocessed.
            // Skip elements with TextOverflow::Ellipsis since they
            // intentionally handle overflow via truncation.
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

                        // Wrapped text is meant to be wider than the box on
                        // one line, so measuring the whole label calls every
                        // wrap a violation. What cannot fit is a single word.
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
                        // The squeeze is measurement, so a text-sized box
                        // around squeezed type is narrower on purpose.
                        // WM's text effects lab caught this check calling
                        // SPECTRE at 0.55 a truncation.
                        text_sz.x *= label.effects().scale_x();

                        // Text wider than container = truncation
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

}  // namespace testing
}  // namespace afterhours
