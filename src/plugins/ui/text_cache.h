#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "../../byte_cache.h"
#include "../../developer.h"
#include "../../ecs.h"

namespace afterhours {

namespace ui {

using MeasureTextFn =
    std::function<Vector2Type(std::string_view text, std::string_view font_name,
                              float font_size, float spacing)>;

template <typename F>
concept TextMeasureFn =
    requires(F fn, std::string_view text, std::string_view font_name,
             float font_size, float spacing) {
      { fn(text, font_name, font_size, spacing) } -> std::same_as<Vector2Type>;
    };

class TextMeasureCache : public BaseComponent {
public:
  static constexpr uint32_t DEFAULT_PRUNE_INTERVAL = 60;
  static constexpr uint32_t DEFAULT_MAX_AGE = 120;
  static constexpr size_t DEFAULT_MAX_ENTRIES = 4096;

  // Compared field-by-field: a bare hash collision (or two sizes whose
  // float bits differ) can never serve another entry's measurement.
  // compute_hash survives only as the bucket hash.
  struct Key {
    std::string text;
    std::string font_name;
    uint32_t font_size_bits = 0;
    uint32_t spacing_bits = 0;
    bool operator==(const Key &) const = default;
    static Key make(std::string_view text, std::string_view font_name,
                    float font_size, float spacing) {
      return {std::string(text), std::string(font_name),
              std::bit_cast<uint32_t>(font_size),
              std::bit_cast<uint32_t>(spacing)};
    }
  };

  // Non-owning twin of Key, so a lookup copies no strings.
  struct KeyView {
    std::string_view text;
    std::string_view font_name;
    uint32_t font_size_bits = 0;
    uint32_t spacing_bits = 0;
    bool operator==(const KeyView &) const = default;
  };

  // Fixed part of an entry's accounted cost; heap string bytes are added
  // on top, so set_max_entries(n) budgets n fixed-cost entries and long
  // texts evict sooner than short ones.
  static constexpr size_t ENTRY_COST = sizeof(Key) + sizeof(Vector2Type);

private:
  struct KeyHash {
    using is_transparent = void;
    size_t operator()(const Key &k) const noexcept {
      return static_cast<size_t>(compute_hash(
          k.text, k.font_name, std::bit_cast<float>(k.font_size_bits),
          std::bit_cast<float>(k.spacing_bits)));
    }
    size_t operator()(const KeyView &k) const noexcept {
      return static_cast<size_t>(compute_hash(
          k.text, k.font_name, std::bit_cast<float>(k.font_size_bits),
          std::bit_cast<float>(k.spacing_bits)));
    }
  };

  struct KeyEq {
    using is_transparent = void;
    bool operator()(const Key &a, const Key &b) const { return a == b; }
    bool operator()(const Key &a, const KeyView &b) const {
      return a.text == b.text && a.font_name == b.font_name &&
             a.font_size_bits == b.font_size_bits &&
             a.spacing_bits == b.spacing_bits;
    }
    bool operator()(const KeyView &a, const Key &b) const {
      return (*this)(b, a);
    }
    bool operator()(const KeyView &a, const KeyView &b) const {
      return a == b;
    }
  };

  static size_t heap_bytes(const std::string &s) {
    // SSO buffers live inside the string object; anything else is a heap
    // allocation of capacity + 1 (for the terminator).
    const auto *object = reinterpret_cast<const char *>(&s);
    const char *data = s.data();
    if (data >= object && data < object + sizeof(s))
      return 0;
    return s.capacity() + 1;
  }

  static size_t entry_cost(const Key &key, const Vector2Type &) {
    return ENTRY_COST + heap_bytes(key.text) + heap_bytes(key.font_name);
  }

  using Cache =
      ByteCache<Key, Vector2Type,
                std::function<size_t(const Key &, const Vector2Type &)>,
                KeyHash, KeyEq>;

  MeasureTextFn measure_fn_;
  Cache cache{DEFAULT_MAX_ENTRIES * ENTRY_COST,
              &TextMeasureCache::entry_cost};
  std::unordered_map<Key, uint32_t, KeyHash, KeyEq> last_used_generation;

  uint32_t current_generation_ = 0;
  uint32_t prune_interval_ = DEFAULT_PRUNE_INTERVAL;
  uint32_t max_age_ = DEFAULT_MAX_AGE;
  size_t max_entries_ = DEFAULT_MAX_ENTRIES;

  uint64_t cache_hits_ = 0;
  uint64_t cache_misses_ = 0;

public:
  TextMeasureCache() = default;

  template <TextMeasureFn F>
  explicit TextMeasureCache(F measure_fn)
      : measure_fn_(std::move(measure_fn)) {}

  template <TextMeasureFn F> void set_measure_function(F fn) {
    measure_fn_ = std::move(fn);
  }

  void set_prune_interval(uint32_t frames) { prune_interval_ = frames; }
  void set_max_age(uint32_t frames) { max_age_ = frames; }
  void set_max_entries(size_t count) {
    max_entries_ = count;
    // count == 0 keeps room for one entry, as before: a zero budget would
    // reject everything (and a count-driven eviction loop would spin).
    cache.set_budget((count == 0 ? 1 : count) * ENTRY_COST);
    for (auto it = last_used_generation.begin();
         it != last_used_generation.end();) {
      if (!cache.contains(it->first))
        it = last_used_generation.erase(it);
      else
        ++it;
    }
  }

  [[nodiscard]] Vector2Type measure(std::string_view text,
                                    std::string_view font_name, float font_size,
                                    float spacing = 1.0f) {
    if (!measure_fn_) {
      return {0.0f, 0.0f};
    }

    const KeyView view{text, font_name, std::bit_cast<uint32_t>(font_size),
                       std::bit_cast<uint32_t>(spacing)};
    if (const Vector2Type *cached = cache.get_view(view)) {
      if (auto it = last_used_generation.find(view);
          it != last_used_generation.end())
        it->second = current_generation_;
      else
        last_used_generation.emplace(Key::make(text, font_name, font_size,
                                               spacing),
                                     current_generation_);
      cache_hits_++;
      return *cached;
    }

    cache_misses_++;
    Vector2Type size = measure_fn_(text, font_name, font_size, spacing);
    const Key key = Key::make(text, font_name, font_size, spacing);
    if (cache.put(key, size))
      last_used_generation.insert_or_assign(key, current_generation_);
    return size;
  }

  [[nodiscard]] Vector2Type measure(const Key &key) {
    return measure(key.text, key.font_name,
                   std::bit_cast<float>(key.font_size_bits),
                   std::bit_cast<float>(key.spacing_bits));
  }

  [[nodiscard]] float measure_width(std::string_view text,
                                    std::string_view font_name, float font_size,
                                    float spacing = 1.0f) {
    return measure(text, font_name, font_size, spacing).x;
  }

  [[nodiscard]] float measure_height(std::string_view text,
                                     std::string_view font_name,
                                     float font_size, float spacing = 1.0f) {
    return measure(text, font_name, font_size, spacing).y;
  }

  void end_frame() {
    current_generation_++;
    if (prune_interval_ > 0 && current_generation_ % prune_interval_ == 0) {
      prune_stale_entries();
    }
  }

  void prune() { prune_stale_entries(); }

  void clear() {
    cache.clear();
    last_used_generation.clear();
    cache_hits_ = 0;
    cache_misses_ = 0;
  }

  [[nodiscard]] size_t size() const { return cache.size(); }
  [[nodiscard]] size_t accounted_bytes() const {
    return cache.accounted_bytes();
  }
  [[nodiscard]] Cache::Stats byte_stats() const { return cache.stats(); }
  [[nodiscard]] uint64_t hits() const { return cache_hits_; }
  [[nodiscard]] uint64_t misses() const { return cache_misses_; }
  [[nodiscard]] uint32_t generation() const { return current_generation_; }

  [[nodiscard]] float hit_rate() const {
    uint64_t total = cache_hits_ + cache_misses_;
    return total > 0 ? static_cast<float>(cache_hits_) / total * 100.0f : 0.0f;
  }

  void reset_stats() {
    cache_hits_ = 0;
    cache_misses_ = 0;
  }

  [[nodiscard]] static uint64_t compute_hash(std::string_view text,
                                             std::string_view font_name,
                                             float font_size, float spacing) {
    constexpr uint64_t FNV_OFFSET = 14695981039346656037ULL;
    constexpr uint64_t FNV_PRIME = 1099511628211ULL;

    uint64_t hash = FNV_OFFSET;
    for (char c : text) {
      hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
      hash *= FNV_PRIME;
    }
    hash ^= 0xFF;
    hash *= FNV_PRIME;

    for (char c : font_name) {
      hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
      hash *= FNV_PRIME;
    }

    const auto *size_bytes = reinterpret_cast<const uint8_t *>(&font_size);
    for (size_t i = 0; i < sizeof(float); ++i) {
      hash ^= size_bytes[i];
      hash *= FNV_PRIME;
    }

    const auto *spacing_bytes = reinterpret_cast<const uint8_t *>(&spacing);
    for (size_t i = 0; i < sizeof(float); ++i) {
      hash ^= spacing_bytes[i];
      hash *= FNV_PRIME;
    }

    return hash;
  }

private:
  void prune_stale_entries() {
    if (current_generation_ < max_age_)
      return;

    uint32_t threshold = current_generation_ - max_age_;
    for (auto it = last_used_generation.begin();
         it != last_used_generation.end();) {
      if (it->second < threshold) {
        cache.erase(it->first);
        it = last_used_generation.erase(it);
      } else {
        ++it;
      }
    }
  }
};

} // namespace ui

} // namespace afterhours
