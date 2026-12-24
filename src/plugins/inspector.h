#pragma once

#include <charconv>
#include <cmath>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "../ecs.h"
#include "command_history.h"
#include "math3d.h"

namespace afterhours::inspector {

enum class Kind { Bool, Int, Float, Text };

struct Field {
  std::string name;
  Kind kind = Kind::Text;
  bool read_only = false;
  std::function<std::string(Entity &)> get;
  std::function<bool(Entity &, const std::string &)> set;
};

namespace detail {
inline std::string format_float(double v) {
  std::string s = std::format("{:.4f}", v);
  while (s.size() > 1 && s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s;
}
template <typename M> bool parse(const std::string &text, M &out) {
  if constexpr (std::is_same_v<M, bool>) {
    if (text == "true" || text == "1") out = true;
    else if (text == "false" || text == "0") out = false;
    else return false;
    return true;
  } else if constexpr (std::is_same_v<M, std::string>) {
    out = text;
    return true;
  } else {
    M value{};
    const auto r =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
      return false;
    if constexpr (std::is_floating_point_v<M>)
      if (!std::isfinite(value)) return false;
    out = value;
    return true;
  }
}
template <typename M> Kind kind_of() {
  if constexpr (std::is_same_v<M, bool>) return Kind::Bool;
  else if constexpr (std::is_integral_v<M>) return Kind::Int;
  else if constexpr (std::is_floating_point_v<M>) return Kind::Float;
  else return Kind::Text;
}
template <typename M> std::string show(const M &v) {
  if constexpr (std::is_same_v<M, bool>) return v ? "true" : "false";
  else if constexpr (std::is_floating_point_v<M>) return format_float(v);
  else if constexpr (std::is_same_v<M, std::string>) return v;
  else return std::to_string(v);
}
} // namespace detail

template <typename T, typename M> Field field(std::string name, M T::*member) {
  return {std::move(name), detail::kind_of<M>(), false,
          [member](Entity &e) { return detail::show(e.get<T>().*member); },
          [member](Entity &e, const std::string &text) {
            M value{};
            if (!detail::parse(text, value)) return false;
            e.get<T>().*member = value;
            return true;
          }};
}
template <typename T, typename M>
Field field_readonly(std::string name, M T::*member) {
  Field f = field(std::move(name), member);
  f.read_only = true;
  f.set = nullptr;
  return f;
}
template <typename T, typename Fn>
Field field_computed(std::string name, Fn &&fn) {
  return {std::move(name), Kind::Text, true,
          [fn = std::forward<Fn>(fn)](Entity &e) mutable {
            return std::string(fn(e.get<T>()));
          },
          nullptr};
}

struct Component {
  std::string name;
  ComponentID id = 0;
  std::function<bool(const Entity &)> present;
  std::vector<Field> fields;
  [[nodiscard]] const Field *field_named(const std::string &n) const {
    for (const auto &f : fields)
      if (f.name == n) return &f;
    return nullptr;
  }
};

struct Registry {
  std::vector<Component> components;

  template <typename T, typename... Fields>
  Registry &component(std::string name, Fields... fields) {
    Component c;
    c.name = std::move(name);
    c.id = components::get_type_id<T>();
    c.present = [](const Entity &e) { return e.has<T>(); };
    c.fields = {std::move(fields)...};
    for (auto &existing : components)
      if (existing.id == c.id) {
        existing = std::move(c);
        return *this;
      }
    components.push_back(std::move(c));
    return *this;
  }
  [[nodiscard]] const Component *named(const std::string &n) const {
    for (const auto &c : components)
      if (c.name == n) return &c;
    return nullptr;
  }
};

struct Row {
  std::string component;
  std::string field;
  std::string value;
  Kind kind = Kind::Text;
  bool read_only = false;
};
struct Tree {
  EntityID entity = -1;
  std::vector<Row> rows;
  int unregistered_components = 0;
};
struct Watch {
  EntityID entity = -1;
  std::string component;
  std::string field;
};

inline std::optional<EntityID>
pick_nearest(const std::vector<std::pair<EntityID, Vec3>> &candidates,
             Vec3 origin, Vec3 direction, float radius = 0.6f) {
  const Vec3 dir = vector3_normalize(direction);
  if (vector3_length_sqr(dir) == 0.f)
    return std::nullopt;
  std::optional<EntityID> best;
  float best_along = 1e30f;
  for (const auto &[id, at] : candidates) {
    const float along =
        vector3_dot_product(vector3_subtract(at, origin), dir);
    if (along < 0.f || along >= best_along)
      continue;
    const Vec3 closest =
        vector3_add(origin, vector3_scale(dir, along));
    if (vector3_distance(at, closest) <= radius) {
      best = id;
      best_along = along;
    }
  }
  return best;
}

struct Inspector {
  Registry registry;
  std::optional<EntityID> selected;
  std::vector<Watch> watches;
  CommandHistory<EntityCollection> history;
  bool enabled = false;

  void select(std::optional<EntityID> id) { selected = id; }
  void watch(EntityID entity, std::string component, std::string field) {
    for (const auto &w : watches)
      if (w.entity == entity && w.component == component && w.field == field)
        return;
    watches.push_back({entity, std::move(component), std::move(field)});
  }

  [[nodiscard]] Tree tree(EntityCollection &world) const {
    Tree out;
    if (!selected)
      return out;
    OptEntity entity = world.getEntityForID(*selected);
    if (!entity)
      return out;
    out.entity = *selected;
    std::set<ComponentID> described;
    for (const auto &c : registry.components) {
      if (!c.present(entity.asE()))
        continue;
      described.insert(c.id);
      for (const auto &f : c.fields)
        out.rows.push_back({c.name, f.name, f.get(entity.asE()), f.kind,
                            f.read_only});
    }
    for (size_t id = entity.asE().componentSet.next_set(0);
         id < max_num_components;
         id = entity.asE().componentSet.next_set(id + 1))
      if (!described.contains(id))
        out.unregistered_components++;
    return out;
  }

  [[nodiscard]] std::optional<std::string>
  value_of(EntityCollection &world, EntityID id, const std::string &component,
           const std::string &field) const {
    const Component *c = registry.named(component);
    OptEntity entity = world.getEntityForID(id);
    if (!c || !entity || !c->present(entity.asE()))
      return std::nullopt;
    const Field *f = c->field_named(field);
    return f ? std::optional<std::string>(f->get(entity.asE()))
             : std::nullopt;
  }

  bool edit(EntityCollection &world, const std::string &component,
            const std::string &field, const std::string &text) {
    if (!selected)
      return false;
    const auto before = value_of(world, *selected, component, field);
    const Component *c = registry.named(component);
    const Field *f = c ? c->field_named(field) : nullptr;
    if (!before || !f || f->read_only || !f->set)
      return false;
    auto command = std::make_unique<FieldEdit>();
    command->owner = this;
    command->entity = *selected;
    command->component = component;
    command->field = field;
    command->before = *before;
    command->after = text;
    if (!command->apply(world, text))
      return false;
    history.push(std::move(command));
    return true;
  }
  bool undo(EntityCollection &world) { return history.undo(world); }
  bool redo(EntityCollection &world) { return history.redo(world); }

 private:
  struct FieldEdit : Command<EntityCollection> {
    Inspector *owner = nullptr;
    EntityID entity = -1;
    std::string component, field, before, after;
    bool apply(EntityCollection &world, const std::string &text) {
      const Component *c = owner->registry.named(component);
      OptEntity e = world.getEntityForID(entity);
      if (!c || !e || !c->present(e.asE()))
        return false;
      const Field *f = c->field_named(field);
      return f && f->set && f->set(e.asE(), text);
    }
    void execute(EntityCollection &world) override { (void)apply(world, after); }
    void undo(EntityCollection &world) override { (void)apply(world, before); }
    [[nodiscard]] std::string description() const override {
      return component + "." + field + " = " + after;
    }
  };
};

} // namespace afterhours::inspector
