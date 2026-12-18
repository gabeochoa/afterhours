#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace afterhours {

// Byte-budgeted LRU. Cost may price the value alone, size_t(const V&), or
// the whole entry, size_t(const K&, const V&) -- the latter is how a cache
// whose keys own heap memory (strings) charges for it. Hash/Eq may be
// transparent (is_transparent) to look entries up by a non-owning view of
// the key via get_view/contains_view without materialising a K.
template <typename K, typename V,
          typename Cost = std::function<std::size_t(const V &)>,
          typename Hash = std::hash<K>, typename Eq = std::equal_to<K>>
class ByteCache {
public:
  struct Stats {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t evictions = 0;
    std::uint64_t rejections = 0;
    std::size_t accounted_bytes = 0;
    std::size_t entries = 0;
    std::size_t budget_bytes = 0;
  };

  ByteCache() = default;

  explicit ByteCache(std::size_t bytes, Cost cost = Cost{})
      : budget_bytes(bytes), cost_fn(std::move(cost)) {
    ensure_cost_fn();
  }

  void set_cost(Cost cost) {
    cost_fn = std::move(cost);
    ensure_cost_fn();
    accounted = 0;
    for (auto &node : lru_list) {
      node.cost = compute_cost(node.key, node.value);
      accounted += node.cost;
    }
    evict_until(budget_bytes);
  }

  void set_budget(std::size_t bytes) {
    budget_bytes = bytes;
    evict_until(budget_bytes);
  }

  [[nodiscard]] std::size_t budget() const { return budget_bytes; }

  [[nodiscard]] const V *get(const K &key) { return get_view(key); }

  template <typename View>
  [[nodiscard]] const V *get_view(const View &view) {
    auto it = index.find(view);
    if (it == index.end()) {
      miss_count++;
      return nullptr;
    }
    lru_list.splice(lru_list.begin(), lru_list, it->second);
    hit_count++;
    return &it->second->value;
  }

  [[nodiscard]] bool contains(const K &key) const {
    return contains_view(key);
  }

  template <typename View>
  [[nodiscard]] bool contains_view(const View &view) const {
    return index.find(view) != index.end();
  }

  bool put(K key, V value) {
    const std::size_t cost = compute_cost(key, value);
    if (cost > budget_bytes) {
      reject_count++;
      return false;
    }
    auto existing = index.find(key);
    if (existing != index.end()) {
      accounted -= existing->second->cost;
      lru_list.erase(existing->second);
      index.erase(existing);
    }
    while (accounted + cost > budget_bytes && !lru_list.empty()) {
      evict_lru();
    }
    lru_list.push_front(Node{key, std::move(value), cost});
    index.emplace(lru_list.front().key, lru_list.begin());
    accounted += cost;
    return true;
  }

  bool erase(const K &key) {
    auto it = index.find(key);
    if (it == index.end())
      return false;
    accounted -= it->second->cost;
    lru_list.erase(it->second);
    index.erase(it);
    return true;
  }

  void clear() {
    lru_list.clear();
    index.clear();
    accounted = 0;
  }

  void shrink_to(std::size_t bytes) { evict_until(bytes); }

  [[nodiscard]] std::size_t size() const { return index.size(); }
  [[nodiscard]] bool empty() const { return index.empty(); }
  [[nodiscard]] std::size_t accounted_bytes() const { return accounted; }

  [[nodiscard]] Stats stats() const {
    return Stats{hit_count, miss_count, evict_count, reject_count, accounted,
                 index.size(), budget_bytes};
  }

  void reset_stats() {
    hit_count = 0;
    miss_count = 0;
    evict_count = 0;
    reject_count = 0;
  }

private:
  struct Node {
    K key;
    V value;
    std::size_t cost = 0;
  };

  static constexpr bool kCostTakesKey =
      std::invocable<Cost &, const K &, const V &>;

  void ensure_cost_fn() {
    if constexpr (kCostTakesKey) {
      if constexpr (std::assignable_from<
                        Cost &, std::size_t (*)(const K &, const V &)>) {
        if (!cost_fn)
          cost_fn = [](const K &, const V &value) { return sizeof(value); };
      }
    } else if constexpr (std::assignable_from<
                             Cost &, std::size_t (*)(const V &)>) {
      if (!cost_fn)
        cost_fn = [](const V &value) { return sizeof(value); };
    }
  }

  [[nodiscard]] std::size_t compute_cost(const K &key, const V &value) {
    if constexpr (kCostTakesKey) {
      if constexpr (std::assignable_from<
                        Cost &, std::size_t (*)(const K &, const V &)>) {
        if (!cost_fn)
          return sizeof(value);
      }
      return cost_fn(key, value);
    } else {
      if constexpr (std::assignable_from<
                        Cost &, std::size_t (*)(const V &)>) {
        if (!cost_fn)
          return sizeof(value);
      }
      return cost_fn(value);
    }
  }

  void evict_lru() {
    if (lru_list.empty())
      return;
    auto &victim = lru_list.back();
    accounted -= victim.cost;
    index.erase(victim.key);
    lru_list.pop_back();
    evict_count++;
  }

  void evict_until(std::size_t bytes) {
    while (accounted > bytes && !lru_list.empty())
      evict_lru();
  }

  std::size_t budget_bytes = SIZE_MAX;
  Cost cost_fn;
  std::list<Node> lru_list;
  std::unordered_map<K, typename std::list<Node>::iterator, Hash, Eq> index;
  std::size_t accounted = 0;
  std::uint64_t hit_count = 0;
  std::uint64_t miss_count = 0;
  std::uint64_t evict_count = 0;
  std::uint64_t reject_count = 0;
};

}
