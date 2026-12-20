#pragma once

// The two EntityHelper bodies that are a walk rather than a forward.

#include "entity_helper.h"

namespace afterhours {

AH_DEF RefEntities EntityHelper::get_ref_entities() {
  RefEntities matching;
  const auto &ents = get_entities();
  matching.reserve(ents.size());
  for (const auto &e : ents) {
    if (!e)
      continue;
    matching.push_back(*e);
  }
  return matching;
}

AH_DEF void EntityHelper::forEachEntity(
    const std::function<ForEachFlow(Entity &)> &cb) {
  for (const auto &e : get_entities()) {
    if (!e)
      continue;
    const auto fef = cb(*e);
    if (fef == 1)
      continue;
    if (fef == 2)
      break;
  }
}

} // namespace afterhours
