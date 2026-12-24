#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>
#include <bit>
#include <optional>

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

private:
  static constexpr size_t ENTRY_COST = sizeof(uint64_t) + sizeof(Vector2Type);

  MeasureTextFn measure_fn_;
  ByteCache<uint64_t, Vector2Type> cache{
      DEFAULT_MAX_ENTRIES * ENTRY_COST,
      [](const Vector2Type &) { return ENTRY_COST; }};
  // The cache key is still a bare hash (typed keys are #292's job), but the
  // font name survives beside it. Without it, dropping one reloaded face
  // meant dropping every other font's measurements too.
  struct EntryMeta {
    uint32_t last_used = 0;
    std::string font_name;
  };
  std::unordered_map<uint64_t, EntryMeta> meta_;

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
    cache.set_budget((count == 0 ? 1 : count) * ENTRY_COST);
    drop_evicted_meta();
  }

  [[nodiscard]] Vector2Type measure(std::string_view text,
                                    std::string_view font_name, float font_size,
                                    float spacing = 1.0f) {
    if (!measure_fn_) {
      return {0.0f, 0.0f};
    }

    uint64_t key = compute_hash(text, font_name, font_size, spacing);
    if (const Vector2Type *cached = cache.get(key)) {
      auto meta = meta_.find(key);
      // A hash collision across fonts must not serve the other face's size.
      // Same-font collisions stay the bare hash's known limit until #292.
      if (meta == meta_.end() || meta->second.font_name == font_name) {
        meta_[key] = {current_generation_, std::string(font_name)};
        cache_hits_++;
        return *cached;
      }
      cache.erase(key);
      meta_.erase(key);
    }

    cache_misses_++;
    Vector2Type size = measure_fn_(text, font_name, font_size, spacing);
    if (cache.put(key, size)) {
      meta_[key] = {current_generation_, std::string(font_name)};
      // ByteCache evicts silently, so metadata can outlive its entry by a
      // little. Sweep only once the slack is worth the walk.
      if (meta_.size() > cache.size() + 64)
        drop_evicted_meta();
    }
    return size;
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

  // Drop every measurement taken against one named font and keep the rest.
  // Returns how many live entries went, so an unknown name is a plain 0
  // rather than a silent whole-cache clear. Stats stay: hits and misses
  // describe the cache's history, not its current contents.
  size_t invalidate_font(std::string_view font_name) {
    size_t dropped = 0;
    for (auto it = meta_.begin(); it != meta_.end();) {
      if (it->second.font_name != font_name) {
        ++it;
        continue;
      }
      if (cache.erase(it->first))
        dropped++;
      it = meta_.erase(it);
    }
    return dropped;
  }

  void clear() {
    cache.clear();
    meta_.clear();
    cache_hits_ = 0;
    cache_misses_ = 0;
  }

  [[nodiscard]] size_t size() const { return cache.size(); }
  [[nodiscard]] size_t accounted_bytes() const {
    return cache.accounted_bytes();
  }
  [[nodiscard]] ByteCache<uint64_t, Vector2Type>::Stats byte_stats() const {
    return cache.stats();
  }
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
  void drop_evicted_meta() {
    std::erase_if(meta_,
                  [&](const auto &entry) { return !cache.contains(entry.first); });
  }

  void prune_stale_entries() {
    if (current_generation_ < max_age_)
      return;

    uint32_t threshold = current_generation_ - max_age_;
    for (auto it = meta_.begin(); it != meta_.end();) {
      if (it->second.last_used < threshold) {
        cache.erase(it->first);
        it = meta_.erase(it);
      } else {
        ++it;
      }
    }
  }
};

// The answer to "what size does this text auto-fit to in this box".
//
// Backend measurement is memoised on raylib and sokol, but the binary search
// in position_text_ex still asked it eight-odd times per label per frame, and
// a wrapping label re-split and re-wrapped its words at every candidate size.
// This remembers the search's answer instead. It lives on FontManager rather
// than in the shared TextMeasureCache on purpose: the renderer measures the
// manager it was handed, which is not always the singleton the shared cache's
// measure function reads, so a shared fit cache could serve one manager's
// face to another.
class TextFitCache {
public:
  static constexpr size_t kMaxEntries = 512;

  // Everything the search depends on, and nothing else. The container's
  // position and the alignment are absent because placement is cheap and is
  // recomputed from the answer; a pinned line height is absent because
  // auto-fit ignores it. Floats compare exactly -- quantising them is how
  // the wrap memo came to serve 100px lines for a 100.01px box (#292).
  struct Question {
    std::string_view text;
    std::string_view font_name;
    float max_width = 0.f;
    float max_height = 0.f;
    float extra_spacing = 0.f;
    float scale_x = 1.f;
    float backend_scale = 1.f; // sokol DPI; its measures depend on it
    int overflow = 0;
    uint64_t generation = 0; // measure_memo's; a font reload retires entries
  };
  struct Answer {
    float font_size = 0.f;
    bool text_fits = true;
    Vector2Type text_size{0.f, 0.f};
  };

  std::optional<Answer> lookup(const Question &q) {
    const auto it = index_.find(hash_of(q));
    if (it == index_.end() || !same(it->second->question, q)) {
      misses_++;
      return std::nullopt;
    }
    lru_.splice(lru_.begin(), lru_, it->second);
    hits_++;
    return it->second->answer;
  }

  void store(const Question &q, Answer answer) {
    const uint64_t hash = hash_of(q);
    if (const auto dup = index_.find(hash); dup != index_.end()) {
      lru_.erase(dup->second);
      index_.erase(dup);
    }
    while (index_.size() >= kMaxEntries) {
      index_.erase(lru_.back().hash);
      lru_.pop_back();
    }
    lru_.push_front(Entry{hash,
                          Owned{std::string(q.text), std::string(q.font_name),
                                q.max_width, q.max_height, q.extra_spacing,
                                q.scale_x, q.backend_scale, q.overflow,
                                q.generation},
                          answer});
    index_[hash] = lru_.begin();
  }

  // One face's fits, not everyone's -- the same door TextMeasureCache has.
  size_t invalidate_font(std::string_view font_name) {
    size_t dropped = 0;
    for (auto it = lru_.begin(); it != lru_.end();) {
      if (it->question.font_name != font_name) {
        ++it;
        continue;
      }
      index_.erase(it->hash);
      it = lru_.erase(it);
      dropped++;
    }
    return dropped;
  }

  void clear() {
    lru_.clear();
    index_.clear();
  }
  [[nodiscard]] size_t size() const { return index_.size(); }
  [[nodiscard]] uint64_t hits() const { return hits_; }
  [[nodiscard]] uint64_t misses() const { return misses_; }

private:
  struct Owned {
    std::string text;
    std::string font_name;
    float max_width, max_height, extra_spacing, scale_x, backend_scale;
    int overflow;
    uint64_t generation;
  };
  struct Entry {
    uint64_t hash;
    Owned question;
    Answer answer;
  };

  // The hash only picks a bucket; the stored question decides the hit, so a
  // collision is a miss that replaces the entry, never another label's size.
  static bool same(const Owned &a, const Question &q) {
    return a.text == q.text && a.font_name == q.font_name &&
           a.max_width == q.max_width && a.max_height == q.max_height &&
           a.extra_spacing == q.extra_spacing && a.scale_x == q.scale_x &&
           a.backend_scale == q.backend_scale && a.overflow == q.overflow &&
           a.generation == q.generation;
  }
  static uint64_t hash_of(const Question &q) {
    uint64_t h = 14695981039346656037ULL;
    const auto mix = [&h](uint64_t v) {
      h ^= v;
      h *= 1099511628211ULL;
    };
    for (unsigned char c : q.text)
      mix(c);
    mix(0xff);
    for (unsigned char c : q.font_name)
      mix(c);
    for (float f : {q.max_width, q.max_height, q.extra_spacing, q.scale_x,
                    q.backend_scale})
      mix(std::bit_cast<uint32_t>(f));
    mix(static_cast<uint64_t>(q.overflow));
    mix(q.generation);
    return h;
  }

  std::list<Entry> lru_;
  std::unordered_map<uint64_t, std::list<Entry>::iterator> index_;
  uint64_t hits_ = 0;
  uint64_t misses_ = 0;
};

} // namespace ui

} // namespace afterhours
