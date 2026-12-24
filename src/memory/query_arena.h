#pragma once

// Query results that live in a frame arena.
//
// gen() allocates a vector per call, which a game running a hundred queries
// a frame feels. The three ways out, in the order to reach for them:
//
//   1. for_each_stream -- no result at all. Right unless you must sort,
//      shuffle, index, or keep the set past the call.
//   2. gen_into(scratch) with a member RefEntities -- zero allocations once
//      warm, one result per scratch. Right for a query one system owns.
//   3. This: several results alive at once in one frame, freed together.
//
//      Arena frame(256 * 1024);
//      // per frame:
//      auto cooks = gen_arena(EntityQuery().whereHasComponent<Cook>(), frame);
//      auto orders = gen_arena(EntityQuery().whereHasComponent<Order>(), frame);
//      std::sort(cooks.begin(), cooks.end(), by_distance);
//      frame.reset();   // every result above dies here, by design
//
// A std::pmr::vector<RefEntity> over a monotonic_buffer_resource works
// through gen_into directly and is the same trade with std's spelling.
//
// Lifetime, both halves: the storage dies at arena.reset(), and the
// RefEntity wrappers never kept the entities alive in the first place, so a
// result must not outlive the cleanup that destroys its entities either.
// Sorting or shuffling a result is fine; it is yours.

#include "../core/entity_query.h"
#include "arena.h"

namespace afterhours {

using ArenaEntities = ArenaVector<RefEntity>;

template <typename Query>
ArenaEntities gen_arena(Query &&query, Arena &arena,
                        size_t initial_capacity = 64) {
  ArenaEntities results(arena, initial_capacity);
  query.gen_into(results);
  return results;
}

} // namespace afterhours
