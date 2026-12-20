#pragma once

// Menus: one anchored list, three entry points. dropdown_menu opens under a
// trigger button, context_menu opens at a point, popover anchors caller-drawn
// content. All share MenuItem and overlay::place, so flipping and dismissal
// behave the same everywhere.

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "../../config.h"
#include "imm_components.h"
#include "overlay.h"

namespace afterhours {
namespace ui {
namespace imm {

enum class MenuMark { None, Check, Radio };

struct MenuItem {
  std::string label;
  std::string shortcut;      // right-aligned hint, e.g. "Cmd+S"
  bool separator = false;    // a rule; not selectable, ignores label
  bool disabled = false;
  MenuMark mark = MenuMark::None;
  bool checked = false;

  static MenuItem sep() {
    MenuItem m;
    m.separator = true;
    return m;
  }
  static MenuItem check(std::string label, bool checked,
                        std::string shortcut = "") {
    MenuItem m;
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.mark = MenuMark::Check;
    m.checked = checked;
    return m;
  }
  static MenuItem radio(std::string label, bool checked,
                        std::string shortcut = "") {
    MenuItem m;
    m.label = std::move(label);
    m.shortcut = std::move(shortcut);
    m.mark = MenuMark::Radio;
    m.checked = checked;
    return m;
  }
};

// Result of a menu: index of the item chosen this frame, or -1.
inline constexpr int kNoMenuSelection = -1;

// Tracks the opening edge, panel, and focus to restore on dismissal.
struct HasMenuState : BaseComponent {
  bool was_open_last_frame = false;
  EntityID panel = -1;
  EntityHandle restore_focus = EntityHandle::invalid();
};

namespace detail {
bool dismiss_menu(UIContextCore &ctx, UIActionPort actions,
                  HasMenuState &state, bool open);

template <typename Ctx>
bool dismiss_menu(Ctx &ctx, HasMenuState &state, bool open) {
  return dismiss_menu(ctx.core(), ctx.action_port(), state, open);
}

// Focus anywhere in a subtree. A menu can use exact-id focus because focusing
// an item means choosing it, but a popover holds arbitrary controls and must
// survive focus landing on one of them.
//
// Walks UP from the focused element, not down from `id`. The tree is cleared
// and rebuilt every frame and a popover runs this check before its caller has
// re-added any content, so walking down would always see an empty subtree.
// ClearUIComponentChildren empties `children` but leaves `parent` intact.
// The upward walk lives on UIContext so the hover query shares it.
inline bool focus_within(UIContextCore &ctx, EntityID id) {
  return ctx.focus_in_subtree(id);
}
} // namespace detail

// The shared list. `anchor` is what it opens against, in screen space.
// Returns the clicked index, or kNoMenuSelection.
int menu_list(UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
              detail::ItemList<MenuItem> items, const RectangleType &anchor,
              bool &open,
              overlay::Placement preferred = overlay::Placement::Below,
              ComponentConfig config = ComponentConfig());

template <typename Container>
int menu_list(HasUIContext auto &ctx, EntityParent ep_pair,
              const Container &items, const RectangleType &anchor, bool &open,
              overlay::Placement preferred = overlay::Placement::Below,
              ComponentConfig config = ComponentConfig()) {
  return menu_list(ctx.core(), ctx.action_port(), ep_pair,
                   detail::item_list<MenuItem>(items), anchor, open, preferred,
                   std::move(config));
}

// Trigger button plus a menu beneath it.
int dropdown_menu(UIContextCore &ctx, UIActionPort actions,
                  EntityParent ep_pair, const std::string &label,
                  detail::ItemList<MenuItem> items, bool &open,
                  ComponentConfig config = ComponentConfig());

template <typename Container>
int dropdown_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                  const std::string &label, const Container &items, bool &open,
                  ComponentConfig config = ComponentConfig()) {
  return dropdown_menu(ctx.core(), ctx.action_port(), ep_pair, label,
                       detail::item_list<MenuItem>(items), open, std::move(config));
}

// A menu at a point, for right-click. `at` is in screen space.
int context_menu(UIContextCore &ctx, UIActionPort actions, EntityParent ep_pair,
                 detail::ItemList<MenuItem> items, const Vector2Type &at,
                 bool &open, ComponentConfig config = ComponentConfig());

template <typename Container>
int context_menu(HasUIContext auto &ctx, EntityParent ep_pair,
                 const Container &items, const Vector2Type &at, bool &open,
                 ComponentConfig config = ComponentConfig()) {
  return context_menu(ctx.core(), ctx.action_port(), ep_pair,
                      detail::item_list<MenuItem>(items), at, open, std::move(config));
}

// An anchored panel whose contents the caller draws. Same placement and
// dismissal as a menu; the difference is what closes it -- see focus_within.
//
//   auto pop = popover(ctx, mk(entity), anchor, open, Placement::Below,
//                      ComponentConfig{}.with_size({pixels(220),
//                                                   pixels(140)}));
//   if (pop)
//     button(ctx, mk(pop.ent(), 0), ComponentConfig{}.with_label("Apply"));
//
// Returns the panel, falsy when closed, so the body only runs when open.
ElementResult popover(UIContextCore &ctx, UIActionPort actions,
                      EntityParent ep_pair, const RectangleType &anchor,
                      bool &open,
                      overlay::Placement preferred = overlay::Placement::Below,
                      ComponentConfig config = ComponentConfig());

inline ElementResult
popover(HasUIContext auto &ctx, EntityParent ep_pair,
        const RectangleType &anchor, bool &open,
        overlay::Placement preferred = overlay::Placement::Below,
        ComponentConfig config = ComponentConfig()) {
  return popover(ctx.core(), ctx.action_port(), ep_pair, anchor, open,
                 preferred, std::move(config));
}

} // namespace imm
} // namespace ui
} // namespace afterhours

#ifndef AH_COMPILED
#include "menu_impl.h"
#endif
