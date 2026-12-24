#pragma once

#include "base_component.h"
#include "system_timing.h"

#include <array>
#include <cstdint>
#include <vector>

namespace afterhours {

// Literal counts; docs/profiling.md has the full contract.
struct EcsCounterTotals {
  std::uint64_t queries = 0;
  std::uint64_t query_results = 0;
  std::uint64_t merges = 0;
  std::uint64_t merged_temp_entities = 0;
  std::uint64_t component_gets = 0;
  std::uint64_t component_has_checks = 0;

  bool operator==(const EcsCounterTotals &) const = default;
};

// component is a components::get_type_id<T>() id; there's no name registry.
struct EcsComponentAccess {
  ComponentID component = 0;
  std::uint64_t gets = 0;
  std::uint64_t has_checks = 0;
};

struct EcsCounters {
  // Completed frames only; unfinished work is in neither.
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

// Per thread, so nothing here needs to be atomic.
inline EcsCounterState &ecs_counter_state() {
  static thread_local EcsCounterState state;
  return state;
}

// Counting runs only while a collector on this thread records.
inline void ecs_counters_begin_recording() {
  ++ecs_counter_state().recording;
}
inline void ecs_counters_end_recording() {
  --ecs_counter_state().recording;
}
inline EcsCounterSample ecs_counters_now() {
  return ecs_counter_state().sample;
}

inline EcsCounterSample *recording_sample() {
  EcsCounterState &state = ecs_counter_state();
  return state.recording ? &state.sample : nullptr;
}
inline void note_ecs_query(std::size_t results) {
  if (auto *s = recording_sample()) {
    ++s->totals.queries;
    s->totals.query_results += results;
  }
}
inline void note_ecs_merge(std::size_t temp_entities) {
  if (auto *s = recording_sample()) {
    ++s->totals.merges;
    s->totals.merged_temp_entities += temp_entities;
  }
}
inline void note_ecs_get(ComponentID id) {
  if (auto *s = recording_sample()) {
    ++s->totals.component_gets;
    if (id < max_num_components)
      ++s->gets[id];
  }
}
inline void note_ecs_has(ComponentID id) {
  if (auto *s = recording_sample()) {
    ++s->totals.component_has_checks;
    if (id < max_num_components)
      ++s->has_checks[id];
  }
}

// Baselines let collectors record overlapping windows independently.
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
