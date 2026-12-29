#pragma once

// Layout QA as queries over the tree that was actually laid out.
//
// assert_no_overflow answers "is it on screen" and assert_within_parents
// adds containment, but neither can see two controls on top of each other,
// or a control under a HUD -- WM's overlap audit missed 45 controls under
// the launcher/HUD because every one of them was on screen and inside its
// parent. This is that audit in the library: named bounds, overlap,
// occlusion, off-screen and parent overflow, over screen-space rects with
// clips applied, so a scrolled list is judged by what shows rather than by
// where its content would be.
//
// Rects are screen bounds, so rotation, scale, skew, perspective and a
// layout animation all audit as the box round what actually paints. A
// feathered clip still clips to its box here; the soft edge is inside it.

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "components.h"
#include "context.h"
#include "systems.h"
#include "ui_collection.h"

namespace afterhours {
namespace ui {
namespace layout_qa {

struct ElementBounds {
  EntityID id = -1;
  EntityID parent = -1;
  std::string name;
  RectangleType screen{}; // where layout and transforms put it
  // What of it can show: clips and the viewport applied. Nothing when it is
  // clipped or scrolled entirely away.
  std::optional<RectangleType> visible;
  int layer = 0;
  bool interactive = false;
  bool tab_focusable = false;
  bool in_scroller = false;
  bool absolute = false;
  bool opaque = false;
};

enum struct IssueKind {
  Overlap,             // two controls sharing visible pixels
  Occluded,            // a control mostly under an opaque higher layer
  OffScreen,           // rendered, and none of it in the viewport
  PartiallyOffScreen,  // rendered, and some of it past an edge
  ParentOverflow,      // outside the parent's content box
  FocusableNotVisible, // Tab can reach it and nobody can see it
};

struct Issue {
  IssueKind kind;
  std::string element;
  std::string other; // the second element, where there is one
  RectangleType rect{};
  RectangleType other_rect{};
  std::string detail;
};

struct Options {
  // Zero means ask ProvidesCurrentResolution, then 1280x720.
  float viewport_width = 0.f;
  float viewport_height = 0.f;
  // Grid snapping moves edges by about a unit; overlap thinner than this on
  // either axis is rounding, not two controls fighting.
  float tolerance = 2.f;
  // A control this much covered by one opaque higher layer is occluded.
  float occlusion_fraction = 0.5f;
  // Names that never appear in an issue (a deliberate scrim, a debug HUD).
  std::set<std::string> ignore;
  // Pairs a caller means: return true to allow this overlap/occlusion.
  std::function<bool(const ElementBounds &, const ElementBounds &)>
      allow_pair;
};

struct Report {
  std::vector<ElementBounds> elements;
  std::vector<Issue> issues;
  // Elements examined. Zero means the audit scanned nothing -- a screen that
  // was never built -- and callers must not read that as clean.
  size_t scanned = 0;

  std::vector<Issue> of(IssueKind kind) const {
    std::vector<Issue> out;
    for (const Issue &issue : issues)
      if (issue.kind == kind)
        out.push_back(issue);
    return out;
  }
  const ElementBounds *bounds_of(const std::string &name) const {
    for (const ElementBounds &e : elements)
      if (e.name == name)
        return &e;
    return nullptr;
  }
  bool clean() const { return scanned > 0 && issues.empty(); }
};

inline const char *issue_kind_name(IssueKind kind) {
  switch (kind) {
  case IssueKind::Overlap: return "OVERLAP";
  case IssueKind::Occluded: return "OCCLUDED";
  case IssueKind::OffScreen: return "OFF-SCREEN";
  case IssueKind::PartiallyOffScreen: return "EDGE";
  case IssueKind::ParentOverflow: return "PARENT";
  case IssueKind::FocusableNotVisible: return "FOCUS";
  }
  return "UNKNOWN";
}

namespace detail_qa {
inline std::optional<RectangleType> intersection(RectangleType a,
                                                 RectangleType b) {
  const RectangleType r = detail::intersect_rects(a, b);
  if (r.width <= 0.f || r.height <= 0.f)
    return std::nullopt;
  return r;
}
inline bool is_ancestor(EntityID maybe_ancestor, EntityID id,
                        const std::vector<ElementBounds> &all) {
  // Walk the live tree, not the report: an ancestor too small or hidden to
  // be reported is still an ancestor.
  (void)all;
  EntityID current = id;
  for (int depth = 0; depth < 64 && current >= 0; ++depth) {
    auto opt = UICollectionHolder::getEntityForID(current);
    if (!opt.valid() || !opt.asE().has<UIComponent>())
      return false;
    current = opt.asE().get<UIComponent>().parent;
    if (current == maybe_ancestor)
      return true;
  }
  return false;
}
inline std::string rect_text(RectangleType r) {
  return std::format("({:.0f},{:.0f}) {:.0f}x{:.0f}", r.x, r.y, r.width,
                     r.height);
}
} // namespace detail_qa

inline Report audit(Options options = {}) {
  Report report;
  float vw = options.viewport_width, vh = options.viewport_height;
  if (vw <= 0.f || vh <= 0.f) {
    auto *pcr = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>();
    vw = pcr ? static_cast<float>(pcr->width()) : 1280.f;
    vh = pcr ? static_cast<float>(pcr->height()) : 720.f;
  }
  const RectangleType viewport{0.f, 0.f, vw, vh};

  for (const auto &held :
       UICollectionHolder::get().collection.get_entities()) {
    if (!held || !held->has<UIComponent>())
      continue;
    Entity &entity = *held;
    const auto &cmp = entity.get<UIComponent>();
    if (!cmp.was_rendered_to_screen || cmp.should_hide ||
        entity.has<ShouldHide>())
      continue;
    if (cmp.computed[Axis::X] < 0 || cmp.computed[Axis::Y] < 0)
      continue;
    RectangleType screen = cmp.rect();
    if (screen.width < 1.f || screen.height < 1.f)
      continue;
    screen = detail::on_screen_bounds(entity, screen);

    ElementBounds b;
    b.id = entity.id;
    b.parent = cmp.parent;
    b.screen = screen;
    b.layer = cmp.render_layer;
    b.absolute = cmp.absolute;
    if (entity.has<UIComponentDebug>() &&
        !entity.get<UIComponentDebug>().name().empty())
      b.name = entity.get<UIComponentDebug>().name();
    else if (entity.has<HasLabel>() && !entity.get<HasLabel>().label.empty())
      b.name = "\"" + entity.get<HasLabel>().label + "\"";
    else
      b.name = "entity_" + std::to_string(entity.id);

    b.interactive = entity.has_any<HasClickListener, HasDragListener,
                                   HasLeftRightListener>() &&
                    !entity.has<IsDisabled>() &&
                    !entity.has<IgnorePointerEvents>();
    b.tab_focusable = b.interactive && !cmp.skip_when_tabbing &&
                      !entity.has_any<SkipWhenTabbing, DoesNotTakeFocus,
                                      Inert>();
    b.opaque = entity.has<HasColor>() && entity.get<HasColor>().color().a >= 240;

    EntityID pid = cmp.parent;
    for (int depth = 0; depth < 64 && pid >= 0; ++depth) {
      auto opt = UICollectionHolder::getEntityForID(pid);
      if (!opt.valid() || !opt.asE().has<UIComponent>())
        break;
      if (opt.asE().has_any<HasScrollView, HasClipChildren>())
        b.in_scroller = true;
      if (opt.asE().has<Inert>())
        b.tab_focusable = false;
      pid = opt.asE().get<UIComponent>().parent;
    }

    std::optional<RectangleType> visible = screen;
    if (auto [has_clip, clip] = detail::compute_intersected_clip_rect(entity);
        has_clip && visible)
      visible = detail_qa::intersection(
          *visible, detail::entity_space_to_screen(entity, clip));
    for (const ClipMask &mask : detail::clip_masks(entity))
      if (visible)
        visible = detail_qa::intersection(
            *visible, detail::on_screen_bounds(entity, mask.rect));
    if (visible)
      visible = detail_qa::intersection(*visible, viewport);
    b.visible = visible;
    report.elements.push_back(std::move(b));
  }
  report.scanned = report.elements.size();
  const auto &all = report.elements;
  const auto ignored = [&](const ElementBounds &e) {
    return options.ignore.contains(e.name);
  };
  const auto allowed = [&](const ElementBounds &a, const ElementBounds &b) {
    return options.allow_pair && options.allow_pair(a, b);
  };

  for (const ElementBounds &e : all) {
    if (ignored(e))
      continue;
    // Inside a scroller or clip, off-screen is the design. Outside one, a
    // rendered element nobody can see is a layout that went somewhere.
    if (!e.in_scroller) {
      if (!e.visible) {
        report.issues.push_back({IssueKind::OffScreen, e.name, "", e.screen,
                                 viewport, "none of it in the viewport"});
      } else if (e.screen.x < -options.tolerance ||
                 e.screen.y < -options.tolerance ||
                 e.screen.x + e.screen.width > vw + options.tolerance ||
                 e.screen.y + e.screen.height > vh + options.tolerance) {
        report.issues.push_back({IssueKind::PartiallyOffScreen, e.name, "",
                                 e.screen, viewport,
                                 "past a viewport edge"});
      }
      if (e.tab_focusable && !e.visible)
        report.issues.push_back({IssueKind::FocusableNotVisible, e.name, "",
                                 e.screen, viewport,
                                 "Tab reaches it and nobody can see it"});
    }

    // Parent containment, same legitimate exceptions as
    // assert_within_parents: scrolling/clipping parents, absolutes, root.
    if (!e.absolute && e.parent >= 0) {
      auto opt = UICollectionHolder::getEntityForID(e.parent);
      if (opt.valid() && opt.asE().has<UIComponent>() &&
          !opt.asE().has_any<HasScrollView, HasClipChildren>()) {
        const auto &pc = opt.asE().get<UIComponent>();
        // Content box in screen space, through the same transforms.
        const ElementBounds *parent_bounds = nullptr;
        for (const ElementBounds &cand : all)
          if (cand.id == e.parent)
            parent_bounds = &cand;
        if (parent_bounds) {
          const RectangleType pr = parent_bounds->screen;
          const float l = pr.x + pc.computed_padd[Axis::left];
          const float t = pr.y + pc.computed_padd[Axis::top];
          const float r = pr.x + pr.width - pc.computed_padd[Axis::right];
          const float bot = pr.y + pr.height - pc.computed_padd[Axis::bottom];
          const float tol = 2.f * options.tolerance;
          if (pr.width >= 1.f && pr.height >= 1.f &&
              (e.screen.x < l - tol || e.screen.y < t - tol ||
               e.screen.x + e.screen.width > r + tol ||
               e.screen.y + e.screen.height > bot + tol)) {
            report.issues.push_back(
                {IssueKind::ParentOverflow, e.name, parent_bounds->name,
                 e.screen, RectangleType{l, t, r - l, bot - t},
                 "outside the parent content box"});
          }
        }
      }
    }
  }

  // Pairs. Controls only for overlap: labels over panels and icons in
  // buttons are composition, and flagging them would bury the real rows.
  for (size_t i = 0; i < all.size(); i++) {
    const ElementBounds &a = all[i];
    if (!a.interactive || !a.visible || ignored(a))
      continue;
    for (size_t j = 0; j < all.size(); j++) {
      if (i == j)
        continue;
      const ElementBounds &b = all[j];
      if (!b.visible || ignored(b) || allowed(a, b))
        continue;
      if (detail_qa::is_ancestor(a.id, b.id, all) ||
          detail_qa::is_ancestor(b.id, a.id, all))
        continue;
      auto shared = detail_qa::intersection(*a.visible, *b.visible);
      if (!shared || shared->width <= options.tolerance ||
          shared->height <= options.tolerance)
        continue;
      if (b.interactive && j > i) {
        report.issues.push_back(
            {IssueKind::Overlap, a.name, b.name, *a.visible, *b.visible,
             std::format("share {:.0f}x{:.0f}px at ({:.0f},{:.0f})",
                         shared->width, shared->height, shared->x, shared->y)});
      }
      // A HUD is not interactive and not an ancestor, so overlap alone
      // never sees it. One opaque higher layer covering most of a control
      // is the launcher-over-controls shape.
      if (b.opaque && b.layer > a.layer) {
        const float covered =
            (shared->width * shared->height) /
            (a.visible->width * a.visible->height);
        if (covered >= options.occlusion_fraction)
          report.issues.push_back(
              {IssueKind::Occluded, a.name, b.name, *a.visible, *b.visible,
               std::format("{:.0f}% under layer {} (control is layer {})",
                           covered * 100.f, b.layer, a.layer)});
      }
    }
  }
  return report;
}

// One line per element, then the issues: what a person reads when an audit
// fails and the names alone are not enough.
inline std::string summary(const Report &report) {
  std::string out =
      std::format("layout: {} elements, {} issue(s)\n", report.scanned,
                  report.issues.size());
  for (const ElementBounds &e : report.elements)
    out += std::format("  {} {} layer={}{}{}\n", e.name,
                       detail_qa::rect_text(e.screen), e.layer,
                       e.interactive ? " interactive" : "",
                       e.visible ? "" : " not-visible");
  for (const Issue &issue : report.issues)
    out += std::format("  [{}] {}{}{} {} -- {}\n",
                       issue_kind_name(issue.kind), issue.element,
                       issue.other.empty() ? "" : " / ", issue.other,
                       detail_qa::rect_text(issue.rect), issue.detail);
  return out;
}

} // namespace layout_qa
} // namespace ui
} // namespace afterhours
