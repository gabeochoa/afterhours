#pragma once

// The colour a label actually paints, and the opacity its ancestors leave
// it. Both renderers ask, validation asks, and an e2e colour assertion has
// to read the same answer or it asserts against a colour nobody drew. None
// of that needs a renderer.

#include <algorithm>

#include "../../ecs.h"
#include "components.h"
#include "ui_collection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {
namespace detail {

static inline float compute_effective_opacity(const Entity &entity) {
  float result = 1.0f;
  EntityID current_id = entity.id;
  int guard = 0;
  while (current_id >= 0 && guard < 64) {
    OptEntity opt_cur = UICollectionHolder::getEntityForID(current_id);
    if (!opt_cur.valid())
      break;
    const Entity &cur = opt_cur.asE();
    if (cur.has<HasOpacity>()) {
      result *= std::clamp(cur.get<HasOpacity>().value, 0.0f, 1.0f);
    }
    if (!cur.has<UIComponent>())
      break;
    EntityID pid = cur.get<UIComponent>().parent;
    if (pid < 0 || pid == current_id)
      break;
    current_id = pid;
    ++guard;
  }
  return std::clamp(result, 0.0f, 1.0f);
}

// Explicit override, else auto-contrast, else theme font; disabled in each.
// Shared by RenderImm and RenderBatched, which had identical copies.
// Disabled text darkens by 0.5 while disabled backgrounds use
// Theme::disabled_variant -- kept as-is, see todo.md D14b.
inline Color resolve_label_color(const HasLabel &hasLabel, const Theme &theme) {
  if (hasLabel.explicit_text_color.has_value()) {
    const Color c = hasLabel.explicit_text_color.value();
    return hasLabel.is_disabled ? colors::darken(c, 0.5f) : c;
  }
  if (hasLabel.background_hint.has_value()) {
    const Color c = colors::auto_text_color(hasLabel.background_hint.value(),
                                            theme.font, theme.darkfont);
    return hasLabel.is_disabled ? colors::darken(c, 0.5f) : c;
  }
  return theme.from_usage(Theme::Usage::Font, hasLabel.is_disabled);
}

} // namespace detail
} // namespace ui
} // namespace afterhours
