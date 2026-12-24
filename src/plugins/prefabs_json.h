#pragma once

// Prefab bundles from a file, over a catalog the game registers once.
//
//   prefabs::Catalog catalog;
//   catalog.component<Transform>("transform",
//       prefabs::json_field("x", &Transform::x),
//       prefabs::json_field("y", &Transform::y));
//   catalog.component<Health>("health", prefabs::json_field("hp", &Health::hp));
//   std::string error;
//   prefabs::load_json(registry, catalog, json::parse(text), &error);
//
//   { "furniture":   { "components": { "transform": {} } },
//     "ice_machine": { "includes": ["furniture"],
//                      "components": { "health": { "hp": 5 } } } }
//
// Only catalogued components and fields can be spelled, so a typo is a load
// error naming the prefab, not a silently missing component at spawn. The
// whole document is validated before anything is defined. Field lists in the
// catalog are the same lists a serialize checksum wants; they ride into the
// bundle signature.

#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "json.h"
#include "prefabs.h"

namespace afterhours::prefabs {

template <typename T> struct JsonField {
  std::string name;
  std::function<bool(T &, const Json &)> set;
};

template <typename T, typename M>
JsonField<T> json_field(std::string name, M T::*member) {
  return {std::move(name), [member](T &obj, const Json &value) {
            try {
              obj.*member = value.template get<M>();
              return true;
            } catch (...) {
              return false;
            }
          }};
}

struct Catalog {
  struct Entry {
    ComponentID id = 0;
    std::vector<std::string> fields;
    // Validates and captures one component object; false with a reason.
    std::function<bool(const Json &, ComponentSpec &, std::string &)> make;
  };
  std::map<std::string, Entry> entries;

  template <typename T, typename... Fields>
  void component(std::string name, Fields... fields) {
    std::vector<JsonField<T>> table{std::move(fields)...};
    Entry entry;
    entry.id = components::get_type_id<T>();
    for (const auto &f : table) entry.fields.push_back(f.name);
    entry.make = [name, table](const Json &doc, ComponentSpec &out,
                               std::string &error) {
      if (!doc.is_object()) {
        error = "component '" + name + "' is not an object";
        return false;
      }
      T probe{};
      std::vector<std::function<void(T &)>> assignments;
      for (const auto &[key, raw] : doc.items()) {
        const JsonField<T> *field = nullptr;
        for (const auto &f : table)
          if (f.name == key) field = &f;
        if (!field) {
          error = "component '" + name + "' has no field '" + key + "'";
          return false;
        }
        if (!field->set(probe, raw)) {
          error = "field '" + name + "." + key + "' has the wrong type";
          return false;
        }
        // Rebuilt per spawn: components are move-only, so there is no
        // prototype to copy.
        assignments.push_back(
            [set = field->set, raw](T &obj) { (void)set(obj, raw); });
      }
      std::vector<std::string> names;
      for (const auto &f : table) names.push_back(f.name);
      out = {name, components::get_type_id<T>(), std::move(names),
             [assignments](Entity &e) {
               T value{};
               for (const auto &assign : assignments) assign(value);
               detail_bundle::replace<T>(e, std::move(value));
             }};
      return true;
    };
    entries[std::move(name)] = std::move(entry);
  }
};

namespace detail_json {
inline bool resolve(const std::string &name, const Json &doc,
                    const Catalog &catalog, const Registry &registry,
                    std::map<std::string, Bundle> &done,
                    std::set<std::string> &visiting, std::string &error) {
  if (done.contains(name))
    return true;
  if (!visiting.insert(name).second) {
    error = "prefab '" + name + "' includes itself";
    return false;
  }
  const Json spec = doc.at(name);
  if (!spec.is_object()) {
    error = "prefab '" + name + "' is not an object";
    return false;
  }
  Bundle bundle;
  if (spec.contains("includes")) {
    if (!spec.at("includes").is_array()) {
      error = "prefab '" + name + "': includes is not an array";
      return false;
    }
    for (const Json &entry : spec.at("includes").array_values()) {
      if (!entry.is_string()) {
        error = "prefab '" + name + "': an include is not a name";
        return false;
      }
      const std::string included = entry.template get<std::string>();
      if (doc.contains(included)) {
        if (!resolve(included, doc, catalog, registry, done, visiting, error))
          return false;
        bundle.add(done[included]);
      } else if (auto known = registry.bundle_of(included)) {
        bundle.add(*known);
      } else {
        error = "prefab '" + name + "' includes unknown '" + included + "'";
        return false;
      }
    }
  }
  if (spec.contains("components")) {
    if (!spec.at("components").is_object()) {
      error = "prefab '" + name + "': components is not an object";
      return false;
    }
    for (const auto &[component_name, raw] : spec.at("components").items()) {
      const auto it = catalog.entries.find(component_name);
      if (it == catalog.entries.end()) {
        error = "prefab '" + name + "' uses uncatalogued component '" +
                component_name + "'";
        return false;
      }
      ComponentSpec made;
      if (!it->second.make(raw, made, error)) {
        error = "prefab '" + name + "': " + error;
        return false;
      }
      bundle.add(std::move(made));
    }
  }
  visiting.erase(name);
  done[name] = std::move(bundle);
  return true;
}
} // namespace detail_json

inline bool load_json(Registry &registry, const Catalog &catalog,
                      const Json &doc, std::string *error = nullptr) {
  std::string why;
  if (!doc.is_object())
    why = "prefab document is not an object";
  std::map<std::string, Bundle> done;
  if (why.empty())
    for (const auto &[name, spec] : doc.items()) {
      (void)spec;
      std::set<std::string> visiting;
      if (!detail_json::resolve(name, doc, catalog, registry, done, visiting,
                                why))
        break;
    }
  if (!why.empty()) {
    if (error) *error = why;
    return false; // nothing defined: the document stands or falls whole
  }
  for (const auto &[name, spec] : doc.items()) {
    (void)spec;
    registry.define_bundle(name, done[name]);
  }
  return true;
}

} // namespace afterhours::prefabs
