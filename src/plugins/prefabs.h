#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../ecs.h"
#include "../library.h"
#include "../type_name.h"

namespace afterhours::prefabs {

using ApplyFn = std::function<void(Entity &)>;


// ---------------------------------------------------------------------------
// Bundles: a prefab as data about components, not only a lambda.
//
//   auto furniture = prefabs::bundle(
//       prefabs::component<Transform>(), prefabs::component<IsSolid>());
//   prefabs::define_bundle("ice_machine", prefabs::bundle(
//       furniture, prefabs::component_with<ItemContainer>([](auto &c) { c.slots = 4; }),
//       prefabs::component_with<HasWork>([](HasWork &w) { w.speed = 1.5f; })));
//
// Composition is by value and later wins per component, so a variant is the
// base bundle plus the one component it changes. What a bundle contains is
// inspectable (component_names, signature) -- the question save and network
// code asks -- and spawning adds the real components, so an existing
// serialize field list sees exactly what a hand-written maker produced.
// prefabs_json.h is the same bundle from a file.
struct ComponentSpec {
  std::string name;
  ComponentID id = 0;
  std::vector<std::string> fields;
  ApplyFn apply;
};

struct Bundle {
  std::vector<ComponentSpec> parts;

  void add(ComponentSpec spec) {
    for (auto &part : parts)
      if (part.id == spec.id) {
        part = std::move(spec); // later wins, position kept
        return;
      }
    parts.push_back(std::move(spec));
  }
  void add(const Bundle &other) {
    for (const auto &part : other.parts) add(part);
  }
  void apply(Entity &entity) const {
    for (const auto &part : parts)
      if (part.apply) part.apply(entity);
  }
  [[nodiscard]] std::vector<std::string> component_names() const {
    std::vector<std::string> out;
    for (const auto &part : parts) out.push_back(part.name);
    return out;
  }
  [[nodiscard]] bool contains(std::string_view name) const {
    for (const auto &part : parts)
      if (part.name == name) return true;
    return false;
  }
  // FNV-1a over component and field names: a bundle that gains a component
  // changes signature, which is the tripwire a save checksum wants. Values
  // are not in it -- retuning a speed is not a format change.
  [[nodiscard]] std::uint64_t signature() const {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&](std::string_view s) {
      for (char c : s) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ull;
      }
      h ^= 0xff;
      h *= 1099511628211ull;
    };
    for (const auto &part : parts) {
      mix(part.name);
      for (const auto &field : part.fields) mix(field);
    }
    return h;
  }
};

namespace detail_bundle {
template <typename T> void replace(Entity &entity, T value) {
  entity.removeComponentIfExists<T>();
  entity.addComponent<T>(std::move(value));
}
} // namespace detail_bundle

// Components are move-only (BaseComponent), so a prototype value cannot be
// copied per spawn: a bundle holds how to make one, never one itself.
template <typename T>
ComponentSpec component(std::vector<std::string> fields = {}) {
  return {std::string(type_name<T>()), components::get_type_id<T>(),
          std::move(fields),
          [](Entity &e) { detail_bundle::replace<T>(e, T{}); }};
}
template <typename T, typename Factory>
ComponentSpec component_from(Factory &&make,
                             std::vector<std::string> fields = {}) {
  return {std::string(type_name<T>()), components::get_type_id<T>(),
          std::move(fields),
          [make = std::forward<Factory>(make)](Entity &e) mutable {
            detail_bundle::replace<T>(e, make());
          }};
}
// For components a value cannot spell: a work callback, a renderer chosen by
// what loaded, anything non-copyable in spirit.
template <typename T, typename Fn>
ComponentSpec component_with(Fn &&init,
                             std::vector<std::string> fields = {}) {
  return {std::string(type_name<T>()), components::get_type_id<T>(),
          std::move(fields),
          [init = std::forward<Fn>(init)](Entity &e) mutable {
            e.removeComponentIfExists<T>();
            init(e.addComponent<T>());
          }};
}

template <typename... Parts> Bundle bundle(Parts &&...parts) {
  Bundle out;
  (out.add(std::forward<Parts>(parts)), ...);
  return out;
}

struct Registry {
  void define(std::string name, ApplyFn builder) {
    if (!builder) return;
    bundles_.erase(name);
    if (impl.contains(name)) {
      impl.storage[name] = std::move(builder);
      return;
    }
    order.push_back(name);
    impl.add(name.c_str(), builder);
  }

  void define_bundle(std::string name, Bundle bundle) {
    Bundle kept = bundle;
    define(name, [bundle = std::move(bundle)](Entity &e) mutable {
      bundle.apply(e);
    });
    bundles_[std::move(name)] = std::move(kept);
  }

  // The bundle behind a name, when it was defined as one. A plain builder
  // lambda answers nullopt rather than pretending to be inspectable.
  [[nodiscard]] std::optional<Bundle> bundle_of(std::string_view name) const {
    const auto it = bundles_.find(std::string(name));
    return it == bundles_.end() ? std::nullopt
                                : std::optional<Bundle>(it->second);
  }

  [[nodiscard]] bool has(std::string_view name) const {
    return impl.contains(std::string(name));
  }

  [[nodiscard]] std::vector<std::string> names() const { return order; }

  void clear() {
    impl.unload_all();
    impl.storage.clear();
    order.clear();
    bundles_.clear();
  }

  OptEntity spawn(EntityCollection &collection, std::string_view name) const {
    return spawn(collection, name, nullptr);
  }

  OptEntity spawn(EntityCollection &collection, std::string_view name,
                  const ApplyFn &overrides) const {
    if (!impl.contains(std::string(name))) return OptEntity{};
    Entity &entity = collection.createEntity();
    impl.get(std::string(name))(entity);
    if (overrides) overrides(entity);
    return OptEntity{entity};
  }

 private:
  struct Impl : Library<ApplyFn> {
    ApplyFn convert_filename_to_object(const char *, const char *) override {
      return ApplyFn{};
    }
    void unload(ApplyFn) override {}
  } impl;
  std::vector<std::string> order;
  std::map<std::string, Bundle> bundles_;
};

inline Registry &registry() {
  static Registry instance;
  return instance;
}

inline void define(std::string name, ApplyFn builder) {
  registry().define(std::move(name), std::move(builder));
}

inline void define_bundle(std::string name, Bundle bundle) {
  registry().define_bundle(std::move(name), std::move(bundle));
}
inline std::optional<Bundle> bundle_of(std::string_view name) {
  return registry().bundle_of(name);
}
inline bool has(std::string_view name) { return registry().has(name); }
inline std::vector<std::string> names() { return registry().names(); }
inline void clear() { registry().clear(); }

inline OptEntity spawn(EntityCollection &collection, std::string_view name,
                       const ApplyFn &overrides = nullptr) {
  return registry().spawn(collection, name, overrides);
}

inline OptEntity spawn(std::string_view name,
                       const ApplyFn &overrides = nullptr) {
  return spawn(EntityHelper::get_default_collection(), name, overrides);
}

} // namespace afterhours::prefabs
