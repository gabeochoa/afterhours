#pragma once

// Sync pos before RebuildSpatialIndex; later writes land next update.
// One result per entry, so direct duplicate ids repeat.
// Non-finite entries skipped; NaN queries empty, infinite bounds allowed.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <unordered_map>
#include <vector>

#include "../core/base_component.h"
#include "../core/entity_query.h"
#include "../core/system.h"
#include "../developer.h"
#include "../ecs.h"

namespace afterhours {

struct spatial_index : developer::Plugin {
  template <typename Id> struct Index {
    struct Entry {
      Id id;
      Vector2Type pos;
    };

    explicit Index(float cell = 64.f)
        : cell_size_(valid_cell_size(cell) ? cell : 64.f) {}

    [[nodiscard]] float cell_size() const { return cell_size_; }

    // Re-grid retained entries; invalid size ignored.
    void set_cell_size(float s) {
      if (!valid_cell_size(s) || s == cell_size_) return;
      cell_size_ = s;
      build(static_layer, static_entries);
      build(dynamic_layer, dynamic_entries);
    }

    void rebuild_static(std::span<const Entry> entries) {
      retain(static_entries, entries);
      build(static_layer, static_entries);
    }
    void rebuild_dynamic(std::span<const Entry> entries) {
      retain(dynamic_entries, entries);
      build(dynamic_layer, dynamic_entries);
    }
    void rebuild(std::span<const Entry> entries) { rebuild_dynamic(entries); }
    void clear_static() {
      static_layer.clear();
      static_entries.clear();
    }
    void clear_dynamic() {
      dynamic_layer.clear();
      dynamic_entries.clear();
    }
    void clear() { clear_static(); clear_dynamic(); }
    [[nodiscard]] std::size_t static_size() const { return static_entries.size(); }
    [[nodiscard]] std::size_t dynamic_size() const { return dynamic_entries.size(); }
    [[nodiscard]] std::size_t size() const { return static_size() + dynamic_size(); }
    [[nodiscard]] bool empty() const { return size() == 0; }

    [[nodiscard]] std::vector<Id> query_radius(Vector2Type center, float r) const {
      std::vector<Id> out;
      if (std::isnan(r) || r < 0.f || !std::isfinite(center.x) ||
          !std::isfinite(center.y))
        return out;
      const float r2 = r * r; // +inf when r is +inf: contains everything
      query_box_cells(center.x - r, center.y - r, center.x + r, center.y + r,
                      [&](const Entry &e) {
                        if (distance_sq(e.pos, center) <= r2) out.push_back(e.id);
                      });
      return out;
    }

    [[nodiscard]] std::vector<Id> query_box(Vector2Type min, Vector2Type max) const {
      std::vector<Id> out;
      if (std::isnan(min.x) || std::isnan(min.y) || std::isnan(max.x) ||
          std::isnan(max.y))
        return out;
      if (min.x > max.x || min.y > max.y) return out;
      query_box_cells(min.x, min.y, max.x, max.y, [&](const Entry &e) {
        if (e.pos.x >= min.x && e.pos.x <= max.x && e.pos.y >= min.y &&
            e.pos.y <= max.y)
          out.push_back(e.id);
      });
      return out;
    }

  private:
    using Layer = std::unordered_map<std::int64_t, std::vector<Entry>>;

    float cell_size_;
    Layer static_layer, dynamic_layer;
    std::vector<Entry> static_entries, dynamic_entries;

    static bool valid_cell_size(float s) { return std::isfinite(s) && s > 0.f; }

    static bool finite_pos(Vector2Type p) {
      return std::isfinite(p.x) && std::isfinite(p.y);
    }

    static void retain(std::vector<Entry> &dst, std::span<const Entry> entries) {
      dst.clear();
      dst.reserve(entries.size());
      for (const auto &e : entries)
        if (finite_pos(e.pos)) dst.push_back(e);
    }

    // Double clamp avoids NaN/huge float-to-int UB; exact filter follows.
    [[nodiscard]] std::int32_t cell_coord(float v) const {
      const double q = std::floor(static_cast<double>(v) / cell_size_);
      if (std::isnan(q)) return 0; // guarded by callers; never cast NaN
      constexpr double hi = static_cast<double>(std::numeric_limits<std::int32_t>::max());
      constexpr double lo = static_cast<double>(std::numeric_limits<std::int32_t>::min());
      if (q >= hi) return std::numeric_limits<std::int32_t>::max();
      if (q <= lo) return std::numeric_limits<std::int32_t>::min();
      return static_cast<std::int32_t>(q);
    }

    static std::int64_t key(std::int32_t cx, std::int32_t cy) {
      return (static_cast<std::int64_t>(cx) << 32) | static_cast<std::uint32_t>(cy);
    }

    void build(Layer &layer, std::span<const Entry> entries) const {
      layer.clear();
      for (const auto &e : entries)
        layer[key(cell_coord(e.pos.x), cell_coord(e.pos.y))].push_back(e);
    }

    template <typename Fn>
    void query_box_cells(float x0, float y0, float x1, float y1, Fn &&fn) const {
      const std::int64_t cx0 = cell_coord(x0), cx1 = cell_coord(x1);
      const std::int64_t cy0 = cell_coord(y0), cy1 = cell_coord(y1);
      const auto width = static_cast<std::uint64_t>(cx1 - cx0 + 1);
      const auto height = static_cast<std::uint64_t>(cy1 - cy0 + 1);
      const std::size_t occupied = static_layer.size() + dynamic_layer.size();
      // Huge range scans occupied cells; comparison is overflow-free.
      if (occupied == 0 || width > occupied / height) {
        for (const Layer *layer : {&static_layer, &dynamic_layer})
          for (const auto &[cell, entries] : *layer)
            for (const auto &e : entries) fn(e);
        return;
      }
      for (const Layer *layer : {&static_layer, &dynamic_layer})
        for (std::int64_t cx = cx0; cx <= cx1; ++cx)
          for (std::int64_t cy = cy0; cy <= cy1; ++cy) {
            auto it = layer->find(key(static_cast<std::int32_t>(cx),
                                       static_cast<std::int32_t>(cy)));
            if (it != layer->end())
              for (const auto &e : it->second) fn(e);
          }
    }
  };

  struct HasSpatialPosition : BaseComponent {
    Vector2Type pos{0.f, 0.f};
    bool is_static = false;

    HasSpatialPosition() = default;
    explicit HasSpatialPosition(Vector2Type p, bool statik = false)
        : pos(p), is_static(statik) {}
  };

  // RebuildSpatialIndex owns index/cache; do not rebuild by hand.
  struct ProvidesSpatialIndex : BaseComponent {
    Index<EntityID> index;

    std::vector<Index<EntityID>::Entry> static_cache;
    bool static_cache_valid = false;
    std::size_t static_rebuilds = 0;

    [[nodiscard]] std::vector<EntityID> query_radius(Vector2Type center, float r) const {
      return index.query_radius(center, r);
    }
    [[nodiscard]] std::vector<EntityID> query_box(Vector2Type min, Vector2Type max) const {
      return index.query_box(min, max);
    }
  };

  // Dynamic every pass; static only when stable stream sequence changes.
  // Removals stop streaming and leave next pass.
  struct RebuildSpatialIndex : System<HasSpatialPosition> {
    void once(float) override {
      auto *provider = EntityHelper::get_singleton_cmp<ProvidesSpatialIndex>();
      if (!provider) return;
      statik_.clear();
      dynamic_.clear();
      EntityQuery().whereHasComponent<HasSpatialPosition>().for_each_stream(
          [this](Entity &e) {
            const auto &hp = e.get<HasSpatialPosition>();
            (hp.is_static ? statik_ : dynamic_).push_back({e.id, hp.pos});
          });
      if (!provider->static_cache_valid ||
          !same_entries(provider->static_cache, statik_)) {
        provider->index.rebuild_static(statik_);
        provider->static_cache = statik_;
        provider->static_cache_valid = true;
        ++provider->static_rebuilds;
      }
      provider->index.rebuild_dynamic(dynamic_);
    }

  private:
    std::vector<Index<EntityID>::Entry> statik_, dynamic_;

    static bool same_entries(std::span<const Index<EntityID>::Entry> a,
                             std::span<const Index<EntityID>::Entry> b) {
      if (a.size() != b.size()) return false;
      for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || a[i].pos.x != b[i].pos.x ||
            a[i].pos.y != b[i].pos.y)
          return false;
      return true;
    }
  };

  [[nodiscard]] static std::vector<EntityID> query_radius(Vector2Type center, float r) {
    const auto *provider = EntityHelper::get_singleton_cmp_const<ProvidesSpatialIndex>();
    return provider ? provider->query_radius(center, r) : std::vector<EntityID>{};
  }

  [[nodiscard]] static std::vector<EntityID> query_box(Vector2Type min, Vector2Type max) {
    const auto *provider = EntityHelper::get_singleton_cmp_const<ProvidesSpatialIndex>();
    return provider ? provider->query_box(min, max) : std::vector<EntityID>{};
  }

  static void add_singleton_components(Entity &entity) {
    entity.addComponent<ProvidesSpatialIndex>();
    EntityHelper::registerSingleton<ProvidesSpatialIndex>(entity);
  }

  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<ProvidesSpatialIndex>>());
  }

  static void register_update_systems(SystemManager &sm) {
    sm.register_update_system(std::make_unique<RebuildSpatialIndex>());
  }
};

static_assert(developer::PluginCore<spatial_index>,
              "spatial_index must implement the core plugin interface");

}
