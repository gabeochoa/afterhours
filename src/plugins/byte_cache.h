#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <unordered_map>
#include <utility>

namespace afterhours {

template <typename K, typename V,
          typename Cost = std::function<std::size_t(const K &, const V &)>,
          typename Hash = std::hash<K>>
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
    std::size_t resident_bytes = 0;
    std::size_t retained_bytes = 0;
  };

  ByteCache() { adopt_default_cost(); }

  explicit ByteCache(std::size_t bytes) : budget_bytes(bytes) {
    adopt_default_cost();
  }

  template <typename F>
  ByteCache(std::size_t bytes, F cost) : budget_bytes(bytes) {
    adopt_cost(std::move(cost));
  }

  template <typename F> void set_cost(F cost) {
    adopt_cost(std::move(cost));
    resident = 0;
    for (auto &record : lru_list) {
      record->recost(charge(record->key, record->value));
      resident += record->cost;
    }
    evict_until(budget_bytes);
  }

  void set_budget(std::size_t bytes) {
    budget_bytes = bytes;
    evict_until(budget_bytes);
  }

  [[nodiscard]] std::size_t budget() const { return budget_bytes; }

  [[nodiscard]] const V *get(const K &key) {
    Record *record = find_record(key);
    return record ? &record->value : nullptr;
  }

  [[nodiscard]] std::shared_ptr<const V> get_shared(const K &key) {
    auto it = index.find(&key);
    if (it == index.end()) {
      miss_count++;
      return nullptr;
    }
    lru_list.splice(lru_list.begin(), lru_list, it->second);
    hit_count++;
    const auto &record = *it->second;
    return std::shared_ptr<const V>(record, &record->value);
  }

  [[nodiscard]] bool contains(const K &key) const {
    return index.find(&key) != index.end();
  }

  bool put(K key, V value) {
    return put_shared(std::move(key), std::move(value)) != nullptr;
  }

  std::shared_ptr<const V> put_shared(K key, V value) {
    const std::size_t cost = charge(key, value);
    if (cost > budget_bytes) {
      reject_count++;
      return nullptr;
    }
    if (cost > budget_bytes - std::min(unavoidable_bytes(), budget_bytes)) {
      reject_count++;
      return nullptr;
    }
    if (auto existing = index.find(&key); existing != index.end()) {
      resident -= (*existing->second)->cost;
      lru_list.erase(existing->second);
      index.erase(existing);
    }
    while (!lru_list.empty() && cost > room())
      evict_lru();
    if (cost > room()) {
      reject_count++;
      return nullptr;
    }
    auto record =
        std::make_shared<Record>(std::move(key), std::move(value), cost, live);
    lru_list.push_front(record);
    index.emplace(&record->key, lru_list.begin());
    resident += cost;
    return std::shared_ptr<const V>(record, &record->value);
  }

  bool erase(const K &key) {
    auto it = index.find(&key);
    if (it == index.end())
      return false;
    resident -= (*it->second)->cost;
    lru_list.erase(it->second);
    index.erase(it);
    return true;
  }

  void clear() {
    lru_list.clear();
    index.clear();
    resident = 0;
  }

  void shrink_to(std::size_t bytes) { evict_until(bytes); }

  [[nodiscard]] std::size_t size() const { return index.size(); }
  [[nodiscard]] bool empty() const { return index.empty(); }
  [[nodiscard]] std::size_t accounted_bytes() const { return *live; }
  [[nodiscard]] std::size_t resident_bytes() const { return resident; }
  [[nodiscard]] std::size_t retained_bytes() const { return *live - resident; }

  [[nodiscard]] Stats stats() const {
    Stats out;
    out.hits = hit_count;
    out.misses = miss_count;
    out.evictions = evict_count;
    out.rejections = reject_count;
    out.accounted_bytes = *live;
    out.entries = index.size();
    out.budget_bytes = budget_bytes;
    out.resident_bytes = resident;
    out.retained_bytes = retained_bytes();
    return out;
  }

  void reset_stats() {
    hit_count = 0;
    miss_count = 0;
    evict_count = 0;
    reject_count = 0;
  }

private:
  struct Record {
    K key;
    V value;
    std::size_t cost = 0;
    std::shared_ptr<std::size_t> live;

    Record(K k, V v, std::size_t c, std::shared_ptr<std::size_t> l)
        : key(std::move(k)), value(std::move(v)), cost(c), live(std::move(l)) {
      *live += cost;
    }
    ~Record() { *live -= cost; }
    Record(const Record &) = delete;
    Record &operator=(const Record &) = delete;

    void recost(std::size_t next) {
      *live = *live - cost + next;
      cost = next;
    }
  };

  struct IndexHash {
    std::size_t operator()(const K *key) const { return Hash{}(*key); }
  };
  struct IndexEqual {
    bool operator()(const K *a, const K *b) const { return *a == *b; }
  };

  void adopt_default_cost() {
    if constexpr (std::default_initializable<Cost> &&
                  (std::invocable<Cost &, const K &, const V &> ||
                   std::invocable<Cost &, const V &>)) {
      Cost cost{};
      if constexpr (requires { static_cast<bool>(cost); }) {
        if (!cost)
          return;
      }
      adopt_cost(std::move(cost));
    }
  }

  template <typename F> void adopt_cost(F cost) {
    if constexpr (requires { static_cast<bool>(cost); }) {
      if (!cost) {
        cost_fn = nullptr;
        return;
      }
    }
    if constexpr (std::invocable<F &, const K &, const V &>) {
      cost_fn = [cost = std::move(cost)](const K &key, const V &value) mutable {
        return cost(key, value);
      };
    } else {
      cost_fn = [cost = std::move(cost)](const K &, const V &value) mutable {
        return cost(value);
      };
    }
  }

  [[nodiscard]] std::size_t charge(const K &key, const V &value) const {
    return cost_fn ? cost_fn(key, value) : sizeof(value);
  }

  [[nodiscard]] std::size_t unavoidable_bytes() const {
    std::size_t total = retained_bytes();
    for (const auto &record : lru_list)
      if (record.use_count() > 1)
        total += record->cost;
    return total;
  }

  [[nodiscard]] std::size_t room() const {
    return budget_bytes - std::min(*live, budget_bytes);
  }

  Record *find_record(const K &key) {
    auto it = index.find(&key);
    if (it == index.end()) {
      miss_count++;
      return nullptr;
    }
    lru_list.splice(lru_list.begin(), lru_list, it->second);
    hit_count++;
    return it->second->get();
  }

  void evict_lru() {
    if (lru_list.empty())
      return;
    resident -= lru_list.back()->cost;
    index.erase(&lru_list.back()->key);
    lru_list.pop_back();
    evict_count++;
  }

  void evict_until(std::size_t bytes) {
    while (*live > bytes && !lru_list.empty())
      evict_lru();
  }

  std::size_t budget_bytes = SIZE_MAX;
  std::function<std::size_t(const K &, const V &)> cost_fn;
  std::shared_ptr<std::size_t> live = std::make_shared<std::size_t>(0);
  std::list<std::shared_ptr<Record>> lru_list;
  std::unordered_map<const K *,
                     typename std::list<std::shared_ptr<Record>>::iterator,
                     IndexHash, IndexEqual>
      index;
  std::size_t resident = 0;
  std::uint64_t hit_count = 0;
  std::uint64_t miss_count = 0;
  std::uint64_t evict_count = 0;
  std::uint64_t reject_count = 0;
};

}
