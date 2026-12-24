#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../memory/arena.h"
#include "../type_name.h"
#include "entity_collection.h"

// Retained-byte attribution, opt in: registered callbacks, one walk
// per snapshot, unregistered types report unknown, not a wrong sizeof.
// No hooks; ecs.h does not include this.
namespace afterhours::retained {

// bytes empty while unknown: zero would be a claim nobody made.
struct Tally {
  size_t components = 0;
  std::optional<uint64_t> bytes;
};

struct ComponentRow {
  ComponentID id = 0;
  // Empty if unregistered (no ComponentID name table exists).
  std::string_view name;
  Tally live;
  Tally pooled;
  Tally awaiting_cleanup;
  // Owned by another collection; apart from live so snapshots don't
  // bill one entity twice.
  Tally aliased;

  bool known() const { return live.bytes.has_value(); }
};

// Not ECS-owned. used only where the source can say both (Arena).
struct ExternalRow {
  std::string name;
  uint64_t bytes = 0;
  std::optional<uint64_t> used;
};

struct Snapshot {
  std::vector<ComponentRow> components; // by ComponentID, present types only
  std::vector<ExternalRow> external;

  size_t live_entities = 0;
  size_t pending_entities = 0; // live, not yet merged out of temp_entities
  size_t awaiting_cleanup_entities = 0;
  size_t aliased_entities = 0;
  size_t pooled_shells = 0;
  size_t pooled_shells_with_components = 0;

  // Known bytes only; pair with unknown count before quoting.
  uint64_t live_bytes() const { return total(&ComponentRow::live); }
  uint64_t pooled_bytes() const { return total(&ComponentRow::pooled); }
  uint64_t awaiting_cleanup_bytes() const {
    return total(&ComponentRow::awaiting_cleanup);
  }
  uint64_t aliased_bytes() const { return total(&ComponentRow::aliased); }
  uint64_t external_bytes() const {
    uint64_t sum = 0;
    for (const auto &row : external) sum = saturating_add(sum, row.bytes);
    return sum;
  }
  size_t unknown_components() const {
    size_t sum = 0;
    for (const auto &row : components)
      if (!row.known())
        sum += row.live.components + row.pooled.components +
               row.awaiting_cleanup.components + row.aliased.components;
    return sum;
  }
  size_t unknown_types() const {
    size_t sum = 0;
    for (const auto &row : components) sum += row.known() ? 0 : 1;
    return sum;
  }
  const ComponentRow *find(ComponentID id) const {
    for (const auto &row : components)
      if (row.id == id) return &row;
    return nullptr;
  }

  static uint64_t saturating_add(uint64_t a, uint64_t b) {
    return std::numeric_limits<uint64_t>::max() - a < b
               ? std::numeric_limits<uint64_t>::max()
               : a + b;
  }

private:
  uint64_t total(Tally ComponentRow::*state) const {
    uint64_t sum = 0;
    for (const auto &row : components)
      if (const auto bytes = (row.*state).bytes)
        sum = saturating_add(sum, *bytes);
    return sum;
  }
};

// Heap capacity, or 0 for short-string storage.
inline uint64_t heap_bytes(const std::string &value) {
  const auto *data = reinterpret_cast<const char *>(value.data());
  const auto *begin = reinterpret_cast<const char *>(&value);
  if (data >= begin && data < begin + sizeof(value)) return 0;
  return static_cast<uint64_t>(value.capacity()) + 1; // the terminator
}

// Heap capacity; elements' own heap is the callback's to sum.
template <class T> uint64_t heap_bytes(const std::vector<T> &value) {
  return static_cast<uint64_t>(value.capacity()) * sizeof(T);
}

class Registry {
  struct Entry {
    std::string_view name;
    std::function<uint64_t(const BaseComponent &)> measure;
  };
  std::map<ComponentID, Entry> entries;
  std::vector<std::function<ExternalRow()>> externals;
  std::unordered_set<std::string> external_names;

public:
  // Bytes dropping one instance would give back, heap it exclusively
  // retains included; shared caches go through add_external. First
  // registration wins.
  template <class T, class Measure> bool add(Measure measure) {
    const ComponentID id = components::get_type_id<T>();
    if (entries.contains(id)) return false;
    entries.emplace(
        id, Entry{type_name<T>(),
                  [measure = std::move(measure)](const BaseComponent &base) {
                    return static_cast<uint64_t>(
                        measure(static_cast<const T &>(base)));
                  }});
    return true;
  }

  template <class T> bool registered() const {
    return entries.contains(components::get_type_id<T>());
  }
  bool empty() const { return entries.empty() && externals.empty(); }

  template <class Measure>
  bool add_external(std::string name, Measure measure) {
    if (name.empty() || !external_names.insert(name).second) return false;
    externals.push_back([name = std::move(name),
                         measure = std::move(measure)]() mutable {
      return ExternalRow{name, static_cast<uint64_t>(measure()),
                         std::nullopt};
    });
    return true;
  }

  // Capacity is retained, used beside it. Arena must outlive registry.
  bool add_arena(std::string name, const Arena &arena) {
    if (name.empty() || !external_names.insert(name).second) return false;
    externals.push_back([name = std::move(name), &arena] {
      return ExternalRow{name, static_cast<uint64_t>(arena.capacity()),
                         static_cast<uint64_t>(arena.used())};
    });
    return true;
  }

  // One walk on the owning thread; callbacks must not mutate the
  // collection. Shells/container capacity are counts, not bytes.
  Snapshot snapshot(const EntityCollection &collection) const {
    Snapshot out;
    std::map<ComponentID, ComponentRow> rows;
    std::unordered_set<const Entity *> seen;

    auto row_for = [&](ComponentID id) -> ComponentRow & {
      auto [it, inserted] = rows.try_emplace(id);
      if (inserted) {
        it->second.id = id;
        if (const auto entry = entries.find(id); entry != entries.end()) {
          it->second.name = entry->second.name;
          for (auto *tally : {&it->second.live, &it->second.pooled,
                               &it->second.awaiting_cleanup,
                               &it->second.aliased})
            tally->bytes = 0;
        }
      }
      return it->second;
    };
    auto count = [&](const Entity &entity, Tally ComponentRow::*state) {
      for (size_t c = entity.componentSet.next_set(0);
           c < max_num_components; c = entity.componentSet.next_set(c + 1)) {
        const BaseComponent *component = entity.componentArray[c].get();
        if (!component) continue;
        ComponentRow &row = row_for(c);
        Tally &tally = row.*state;
        tally.components++;
        if (tally.bytes)
          *tally.bytes = Snapshot::saturating_add(
              *tally.bytes, entries.at(c).measure(*component));
      }
    };

    for (const bool pending : {false, true}) {
      for (const auto &sp :
           pending ? collection.temp_entities
                   : collection.entities_DO_NOT_USE) {
        if (!sp || !seen.insert(sp.get()).second) continue;
        if (!collection.owns(*sp)) {
          out.aliased_entities++;
          count(*sp, &ComponentRow::aliased);
        } else if (sp->cleanup) {
          out.awaiting_cleanup_entities++;
          count(*sp, &ComponentRow::awaiting_cleanup);
        } else {
          out.live_entities++;
          if (pending) out.pending_entities++;
          count(*sp, &ComponentRow::live);
        }
      }
    }
    for (const auto &sp : collection.entity_pool_) {
      if (!sp || !seen.insert(sp.get()).second) continue;
      out.pooled_shells++;
      if (sp->componentSet.next_set(0) < max_num_components)
        out.pooled_shells_with_components++;
      count(*sp, &ComponentRow::pooled);
    }

    for (auto &[_, row] : rows) out.components.push_back(std::move(row));
    for (const auto &measure : externals) out.external.push_back(measure());
    return out;
  }
};

} // namespace afterhours::retained
