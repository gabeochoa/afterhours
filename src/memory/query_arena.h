#pragma once

#include "../core/entity_query.h"
#include "arena.h"

namespace afterhours {

// Results die at arena.reset(); RefEntity never kept entities alive.
using ArenaEntities = ArenaVector<RefEntity>;

template <typename Query>
ArenaEntities gen_arena(Query &&query, Arena &arena,
                        size_t initial_capacity = 64) {
  ArenaEntities results(arena, initial_capacity);
  query.gen_into(results);
  return results;
}

} // namespace afterhours
