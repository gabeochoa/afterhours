#pragma once

// Spatial index plugin: a uniform grid over entity positions with a
// static/dynamic split. Static entries are built once, dynamic entries are
// rebuilt per update, and queries scan both layers.
//
// ECS surface: give entities HasSpatialPosition (sync `pos` from your own
// transform however you like, set `is_static` for geometry that rarely
// moves), register the plugin, and query entity ids by radius/box through
// ProvidesSpatialIndex or the spatial_index::query_* helpers. The nested
// Index<Id> is the plain engine underneath, usable without ECS.
//
// Sync ordering: RebuildSpatialIndex is an update system and runs in
// registration order among update systems. A system that writes
// HasSpatialPosition.pos must be registered BEFORE the plugin's
// register_update_systems() for its writes to be indexed that same update;
// writes from systems registered after it (or from render systems) are
// picked up on the next update. Queries issued between updates read the
// index as of the last rebuild.
//
// Duplicates: a query returns one id per matching ENTRY, not per distinct
// id. The same id present in both layers (or twice in one layer) therefore
// appears twice in the result. The ECS path never produces this — each
// entity streams once and lands in exactly one layer by `is_static` — but
// direct Index users who reuse an id across layers must dedupe themselves
// if they need unique ids.
//
// Non-finite values: entries with a NaN or infinite position are not
// indexed (they can never be inside a finite query). A radius query with a
// NaN radius or a non-finite centre, and a box query with any NaN bound,
// returns nothing; an infinite radius or infinite box bounds are allowed
// and match every indexed entry they geometrically contain.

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
  // Uniform-grid index over caller-supplied {id, pos} entries.
  template <typename Id> struct Index {
    struct Entry {
      Id id;
      Vector2Type pos;
    };

    explicit Index(float cell = 64.f)
        : cell_size_(valid_cell_size(cell) ? cell : 64.f) {}

    [[nodiscard]] float cell_size() const { return cell_size_; }

    // Resizes the grid and rebuilds both layers from the retained entries,
    // so queries stay correct across a resize. A non-positive or
    // non-finite size is ignored (it would divide by zero or worse).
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
    // Convenience: rebuild(points) rebuilds the dynamic layer.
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
    // Retained (finite-position) entries per layer: the source a
    // set_cell_size() resize re-grids from.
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

    // floor(v / cell_size) clamped into int32 range, computed in double.
    // A raw float->int32 cast is UB for NaN and for |v/cell_size| >= 2^31;
    // clamping is safe here because every candidate cell entry is still
    // filtered by its exact position, and far-apart huge coordinates that
    // clamp into the same edge cell only cost a rejected candidate.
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
      // Walking every cell in the AABB is unbounded work for a huge query
      // (r=1e6 at cell 64 is ~1e9 cells). When the cell range exceeds the
      // number of occupied cells, scanning the occupied cells directly is
      // cheaper and equivalent: fn still filters by exact position.
      // width*height > occupied, written overflow-free (height >= 1).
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

  // Opt-in position for indexed entities. `is_static` entries go in the
  // static layer; everything else is rebuilt every update. Sync `pos`
  // from your transform in a system registered before
  // register_update_systems() (see the ordering note at the top).
  struct HasSpatialPosition : BaseComponent {
    Vector2Type pos{0.f, 0.f};
    bool is_static = false;

    HasSpatialPosition() = default;
    explicit HasSpatialPosition(Vector2Type p, bool statik = false)
        : pos(p), is_static(statik) {}
  };

  // Singleton holding the built index. Query it directly, or use the
  // spatial_index::query_* helpers below. The index and the static cache
  // are owned by RebuildSpatialIndex; do not rebuild `index` by hand.
  struct ProvidesSpatialIndex : BaseComponent {
    Index<EntityID> index;

    // The (id, pos) entries last fed to the static layer. The rebuild
    // system compares each update's streamed static entries against this
    // cache and only re-grids the static layer when they differ.
    std::vector<Index<EntityID>::Entry> static_cache;
    bool static_cache_valid = false;
    // How many times the static layer has actually been rebuilt.
    std::size_t static_rebuilds = 0;

    [[nodiscard]] std::vector<EntityID> query_radius(Vector2Type center, float r) const {
      return index.query_radius(center, r);
    }
    [[nodiscard]] std::vector<EntityID> query_box(Vector2Type min, Vector2Type max) const {
      return index.query_box(min, max);
    }
  };

  // Rebuilds the index from every HasSpatialPosition entity, once per
  // update pass, streaming the query instead of materializing it. The
  // dynamic layer is rebuilt every pass; the static layer is rebuilt
  // only when the streamed static (id, pos) set differs from the
  // provider's cache, so a static entity that does move is picked up on
  // the next pass while an unchanged static world costs one comparison.
  // Stream order is entity-pool order, which is stable for an unchanged
  // set, so sequence equality is set equality here. Removed entities and
  // removed HasSpatialPosition components simply stop streaming, so
  // their ids leave both layers on the next pass.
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
    // Scratch retained across passes so steady-state rebuilds allocate
    // nothing once the vectors reach their working size.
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

// Compile-time verification that spatial_index satisfies the PluginCore concept
static_assert(developer::PluginCore<spatial_index>,
              "spatial_index must implement the core plugin interface");

} // namespace afterhours
