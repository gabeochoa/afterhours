#pragma once

#include <format>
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
    std::function<bool(const Json &, ComponentSpec &, std::string &)> make;
  };
  std::map<std::string, Entry> entries;

  template <typename T, typename... Fields>
  void component(std::string name, Fields... fields) {
    std::vector<JsonField<T>> table{std::move(fields)...};
    Entry entry;
    entry.make = [name, table](const Json &doc, ComponentSpec &out,
                               std::string &error) {
      if (!doc.is_object()) {
        error = std::format("component '{}' is not an object", name);
        return false;
      }
      T probe{};
      std::vector<std::function<void(T &)>> assignments;
      for (const auto &[key, raw] : doc.items()) {
        const JsonField<T> *field = nullptr;
        for (const auto &f : table)
          if (f.name == key) field = &f;
        if (!field) {
          error = std::format("component '{}' has no field '{}'", name, key);
          return false;
        }
        if (!field->set(probe, raw)) {
          error = std::format("field '{}.{}' has the wrong type", name, key);
          return false;
        }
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
    error = std::format("prefab '{}' includes itself", name);
    return false;
  }
  const Json spec = doc.at(name);
  if (!spec.is_object()) {
    error = std::format("prefab '{}' is not an object", name);
    return false;
  }
  Bundle bundle;
  if (spec.contains("includes")) {
    if (!spec.at("includes").is_array()) {
      error = std::format("prefab '{}': includes is not an array", name);
      return false;
    }
    for (const Json &entry : spec.at("includes").array_values()) {
      if (!entry.is_string()) {
        error = std::format("prefab '{}': an include is not a name", name);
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
        error = std::format("prefab '{}' includes unknown '{}'", name, included);
        return false;
      }
    }
  }
  if (spec.contains("components")) {
    if (!spec.at("components").is_object()) {
      error = std::format("prefab '{}': components is not an object", name);
      return false;
    }
    for (const auto &[component_name, raw] : spec.at("components").items()) {
      const auto it = catalog.entries.find(component_name);
      if (it == catalog.entries.end()) {
        error = std::format("prefab '{}' uses uncatalogued component '{}'",
                            name, component_name);
        return false;
      }
      ComponentSpec made;
      if (!it->second.make(raw, made, error)) {
        error = std::format("prefab '{}': {}", name, error);
        return false;
      }
      bundle.add(std::move(made));
    }
  }
  visiting.erase(name);
  done[name] = std::move(bundle);
  return true;
}
}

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
    return false; // document is all-or-nothing
  }
  for (const auto &[name, spec] : doc.items()) {
    (void)spec;
    registry.define_bundle(name, done[name]);
  }
  return true;
}

}
