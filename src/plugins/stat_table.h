#pragma once

#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../vendor/magic_enum/magic_enum.hpp"
#endif

#include "../logging.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace afterhours {

enum class StatOperation { Add, Multiply, Divide };

// One enum-keyed table may mix int and float stats. Setting a base fixes
// that key's type; reads and modifiers in another type refuse loudly.
template <typename Key, typename... Types>
  requires(std::is_enum_v<Key> && (std::is_arithmetic_v<Types> && ...))
class StatTable {
  using Value = std::variant<Types...>;
  struct Modifier {
    Key key;
    StatOperation operation;
    Value value;
    std::optional<double> expires_at;
  };
  std::array<std::optional<Value>, magic_enum::enum_count<Key>()> bases{};
  std::vector<Modifier> modifiers;

  static std::optional<size_t> index(Key key) {
    return magic_enum::enum_index(key);
  }
  template <typename T> bool type_matches(Key key, const char *what) const {
    const auto i = index(key);
    if (!i || !bases[*i]) {
      log_error("StatTable {}: {} has no base value", what,
                magic_enum::enum_name(key));
      return false;
    }
    if (!std::holds_alternative<T>(*bases[*i])) {
      log_error("StatTable {}: {} was set in a different type", what,
                magic_enum::enum_name(key));
      return false;
    }
    return true;
  }

 public:
  template <typename T> bool set_base(Key key, T value) {
    static_assert((std::is_same_v<T, Types> || ...),
                  "stat type is not in this table");
    const auto i = index(key);
    if (!i) {
      log_error("StatTable set_base: key is not a {}",
                magic_enum::enum_type_name<Key>());
      return false;
    }
    if (bases[*i] && !std::holds_alternative<T>(*bases[*i])) {
      log_error("StatTable set_base: {} was already set in a different type",
                magic_enum::enum_name(key));
      return false;
    }
    bases[*i] = Value{value};
    return true;
  }

  bool contains(Key key) const {
    const auto i = index(key);
    return i && bases[*i].has_value();
  }
  size_t modifier_count() const { return modifiers.size(); }

  template <typename T>
  bool add_modifier(Key key, StatOperation operation, T value,
                    std::optional<double> expires_at = std::nullopt) {
    static_assert((std::is_same_v<T, Types> || ...));
    if (!type_matches<T>(key, "add_modifier")) return false;
    if (expires_at && !std::isfinite(*expires_at)) {
      log_error("StatTable add_modifier: expiry for {} is not finite",
                magic_enum::enum_name(key));
      return false;
    }
    modifiers.push_back({key, operation, Value{value}, expires_at});
    return true;
  }

  // Modifiers apply in the order they were added, exactly as pharmasea's
  // hourly mods did: add-then-multiply is not multiply-then-add, and the
  // game that queued them knows which it meant. A modifier expiring at T
  // is gone at T. Dividing by zero skips that modifier and logs, rather
  // than poisoning the stat with inf or crashing on integers.
  template <typename T> std::optional<T> get(Key key, double now = 0.0) const {
    static_assert((std::is_same_v<T, Types> || ...));
    if (!type_matches<T>(key, "get")) return std::nullopt;
    T result = std::get<T>(*bases[*index(key)]);
    for (const Modifier &mod : modifiers) {
      if (mod.key != key || (mod.expires_at && now >= *mod.expires_at))
        continue;
      const T value = std::get<T>(mod.value);
      switch (mod.operation) {
      case StatOperation::Add: result = static_cast<T>(result + value); break;
      case StatOperation::Multiply: result = static_cast<T>(result * value); break;
      case StatOperation::Divide:
        if (value == T{}) {
          log_error("StatTable get: divide by zero for {}, modifier skipped",
                    magic_enum::enum_name(key));
        } else {
          result = static_cast<T>(result / value);
        }
        break;
      }
    }
    return result;
  }

  template <typename T> std::optional<T> base(Key key) const {
    if (!type_matches<T>(key, "base")) return std::nullopt;
    return std::get<T>(*bases[*index(key)]);
  }

  // The hour turned over: drop everything temporary, keep permanent mods.
  void clear_temporary() {
    std::erase_if(modifiers, [](const Modifier &m) { return m.expires_at.has_value(); });
  }
  void expire(double now) {
    std::erase_if(modifiers, [now](const Modifier &m) {
      return m.expires_at && now >= *m.expires_at;
    });
  }
  void clear_modifiers(Key key) {
    std::erase_if(modifiers, [key](const Modifier &m) { return m.key == key; });
  }
};

template <typename Key> using MixedStatTable = StatTable<Key, int, float>;

} // namespace afterhours
