#pragma once

#include "base_component.h"
#include "system_timing.h"

#include <array>
#include <cstdint>
#include <vector>

namespace afterhours {

// What the ECS did while a profiling collector was recording. System timings
// say where a frame went; these say how much work the systems asked the ECS
// for, which is usually the question behind a slow one.
//
// Every field counts one named thing, and the names are literal:
//   queries            pipeline executions, so a cached gen() isn't one and
//                      has_values() is
//   query_results      entities those executions produced, which for a
//                      stop-on-first terminal is at most one
//   merges             merge_entity_arrays calls that had temp entities
//   merged_temp_entities  temp entities those merges were handed, including
//                      any dropped for cleanup
//   component_gets     Entity::get<T>() calls, the library's own included
//   component_has_checks  Entity::has<T>() calls; membership and index
//                      rebuilds test the bitset directly and aren't in here
struct EcsCounterTotals {
  std::uint64_t queries = 0;
  std::uint64_t query_results = 0;
  std::uint64_t merges = 0;
  std::uint64_t merged_temp_entities = 0;
  std::uint64_t component_gets = 0;
  std::uint64_t component_has_checks = 0;

  bool operator==(const EcsCounterTotals &) const = default;
};

// Component access by type. The id is components::get_type_id<T>(); the ECS
// keeps no registry of names, so an id is all a snapshot can honestly give
// you, and you match it against the types you care about.
struct EcsComponentAccess {
  ComponentID component = 0;
  std::uint64_t gets = 0;
  std::uint64_t has_checks = 0;
};

struct EcsCounters {
  // Completed frames since the collector last reset, and the most recent
  // completed frame on its own. Unfinished work isn't in either, which is
  // the same rule the system samples follow.
  EcsCounterTotals total;
  EcsCounterTotals last_frame;
  // Cumulative, nonzero types only, in component id order.
  std::vector<EcsComponentAccess> components;
};

namespace detail {

#if AFTERHOURS_ENABLE_PROFILING

struct EcsCounterSample {
  EcsCounterTotals totals;
  std::array<std::uint64_t, max_num_components> gets{};
  std::array<std::uint64_t, max_num_components> has_checks{};
};

struct EcsCounterState {
  EcsCounterSample sample;
  int recording = 0;
};

// One set per thread, plain integers. A collection has one owning thread and
// a collector already shares its thread with the managers it watches, so
// worlds on other threads get their own counters and nothing here needs to
// be atomic. Entity::get() couldn't reach a per-collection counter anyway:
// an entity knows its owner, but a raw or aliased entity doesn't reliably
// name the collection being queried, and chasing that pointer would cost
// more than the count.
inline EcsCounterState &ecs_counter_state() {
  static thread_local EcsCounterState state;
  return state;
}

// Counting only happens while a collector on this thread is recording. With
// profiling compiled in and stopped, a component access pays one predictable
// branch; compiled out, none of this exists.
inline void ecs_counters_begin_recording() {
  ++ecs_counter_state().recording;
}
inline void ecs_counters_end_recording() {
  --ecs_counter_state().recording;
}
inline EcsCounterSample ecs_counters_now() {
  return ecs_counter_state().sample;
}

inline void note_ecs_query(std::size_t results) {
  EcsCounterState &state = ecs_counter_state();
  if (!state.recording)
    return;
  ++state.sample.totals.queries;
  state.sample.totals.query_results += results;
}

inline void note_ecs_merge(std::size_t temp_entities) {
  EcsCounterState &state = ecs_counter_state();
  if (!state.recording)
    return;
  ++state.sample.totals.merges;
  state.sample.totals.merged_temp_entities += temp_entities;
}

inline void note_ecs_get(ComponentID id) {
  EcsCounterState &state = ecs_counter_state();
  if (!state.recording)
    return;
  ++state.sample.totals.component_gets;
  if (id < max_num_components)
    ++state.sample.gets[id];
}

inline void note_ecs_has(ComponentID id) {
  EcsCounterState &state = ecs_counter_state();
  if (!state.recording)
    return;
  ++state.sample.totals.component_has_checks;
  if (id < max_num_components)
    ++state.sample.has_checks[id];
}

// Collectors keep a baseline rather than draining a shared stash, so several
// of them can record overlapping windows on one thread and each snapshot
// still covers only its own.
inline EcsCounterSample ecs_counters_since(const EcsCounterSample &now,
                                           const EcsCounterSample &baseline) {
  EcsCounterSample delta;
  delta.totals.queries = now.totals.queries - baseline.totals.queries;
  delta.totals.query_results =
      now.totals.query_results - baseline.totals.query_results;
  delta.totals.merges = now.totals.merges - baseline.totals.merges;
  delta.totals.merged_temp_entities = now.totals.merged_temp_entities -
                                      baseline.totals.merged_temp_entities;
  delta.totals.component_gets =
      now.totals.component_gets - baseline.totals.component_gets;
  delta.totals.component_has_checks =
      now.totals.component_has_checks - baseline.totals.component_has_checks;
  for (std::size_t i = 0; i < max_num_components; ++i) {
    delta.gets[i] = now.gets[i] - baseline.gets[i];
    delta.has_checks[i] = now.has_checks[i] - baseline.has_checks[i];
  }
  return delta;
}

inline void ecs_counters_add(EcsCounterSample &into,
                             const EcsCounterSample &delta) {
  into.totals.queries += delta.totals.queries;
  into.totals.query_results += delta.totals.query_results;
  into.totals.merges += delta.totals.merges;
  into.totals.merged_temp_entities += delta.totals.merged_temp_entities;
  into.totals.component_gets += delta.totals.component_gets;
  into.totals.component_has_checks += delta.totals.component_has_checks;
  for (std::size_t i = 0; i < max_num_components; ++i) {
    into.gets[i] += delta.gets[i];
    into.has_checks[i] += delta.has_checks[i];
  }
}

inline EcsCounters ecs_counters_snapshot(const EcsCounterSample &total,
                                         const EcsCounterTotals &last_frame) {
  EcsCounters out;
  out.total = total.totals;
  out.last_frame = last_frame;
  for (ComponentID id = 0; id < max_num_components; ++id) {
    if (total.gets[id] == 0 && total.has_checks[id] == 0)
      continue;
    out.components.push_back({id, total.gets[id], total.has_checks[id]});
  }
  return out;
}

#else

inline void note_ecs_query(std::size_t) {}
inline void note_ecs_merge(std::size_t) {}
inline void note_ecs_get(ComponentID) {}
inline void note_ecs_has(ComponentID) {}

#endif

} // namespace detail
} // namespace afterhours
