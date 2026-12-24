#pragma once

#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "settings.h"

#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../vendor/magic_enum/magic_enum.hpp"
#endif

#if defined(AFTER_HOURS_ENABLE_E2E_TESTING)
#include "e2e_testing/command_handlers.h"
#endif

namespace afterhours {

enum class SettingKind { Bool, Int, Float, String, Enum };

template <typename T> struct SettingField {
  std::string name;
  SettingKind kind;
  std::function<json(const T &)> to_json;
  std::function<bool(const json &, std::string &)> check_json;
  std::function<void(T &, const json &)> set_json;
  std::function<bool(T &, std::string_view, std::string &)> set_string;
  std::function<std::string(const T &)> to_string;
};

// An enum in a save file is its name, never its number. A tutorial step
// saved as 3 loaded as a different step after the enum was reordered, and
// nothing in the file said anything was wrong. magic_enum only sees
// enumerators inside its range (-128..128 by default); an enum outside it
// needs MAGIC_ENUM_RANGE_MIN/MAX before this header.
template <typename E> std::string_view enum_name_or_empty(E value) {
  static_assert(std::is_enum_v<E>);
  return magic_enum::enum_name(value);
}
template <typename E>
E enum_from_saved_name(std::string_view name, E fallback) {
  static_assert(std::is_enum_v<E>);
  if (auto value = magic_enum::enum_cast<E>(name)) return *value;
  return fallback;
}
template <typename E> std::string enum_valid_names() {
  std::string out;
  for (const auto name : magic_enum::enum_names<E>()) {
    if (!out.empty()) out += ", ";
    out += name;
  }
  return out;
}

namespace detail {

template <typename M> constexpr SettingKind setting_kind_for() {
  if constexpr (std::is_same_v<M, bool>)
    return SettingKind::Bool;
  else if constexpr (std::is_integral_v<M>)
    return SettingKind::Int;
  else if constexpr (std::is_floating_point_v<M>)
    return SettingKind::Float;
  else if constexpr (std::is_enum_v<M>)
    return SettingKind::Enum;
  else
    return SettingKind::String;
}

inline bool parse_setting_bool(std::string_view s, bool &out) {
  if (s == "true" || s == "1" || s == "yes" || s == "on") out = true;
  else if (s == "false" || s == "0" || s == "no" || s == "off") out = false;
  else return false;
  return true;
}

template <typename M> bool parse_setting_number(std::string_view s, M &out) {
  try {
    size_t used = 0;
    if constexpr (std::is_floating_point_v<M>) {
      out = static_cast<M>(std::stod(std::string(s), &used));
    } else {
      out = static_cast<M>(std::stoll(std::string(s), &used));
    }
    return used == s.size();
  } catch (...) {
    return false;
  }
}

template <typename M> std::string format_setting_value(const M &value) {
  if constexpr (std::is_same_v<M, bool>)
    return value ? "true" : "false";
  else if constexpr (std::is_same_v<M, std::string>)
    return value;
  else
    return std::format("{}", value);
}

} // namespace detail

template <typename T, typename M>
SettingField<T> setting_field(std::string_view name, M T::*member,
                              std::type_identity_t<std::optional<M>> enum_fallback = std::nullopt) {
  if constexpr (std::is_enum_v<M>) {
    // No fallback named: the lowest-valued enumerator (magic_enum's order
    // is by value, not declaration), which is at least a value the enum
    // declares. Name one when that is not a safe landing.
    const M fallback = enum_fallback.value_or(magic_enum::enum_values<M>().front());
    SettingField<T> field;
    field.name = std::string(name);
    field.kind = SettingKind::Enum;
    field.to_json = [member, fallback, name = field.name](const T &obj) {
      std::string_view text = enum_name_or_empty(obj.*member);
      if (text.empty()) {
        log_warn("setting '{}': value {} is not an enumerator, saving '{}'",
                 name, static_cast<long long>(obj.*member),
                 enum_name_or_empty(fallback));
        text = enum_name_or_empty(fallback);
      }
      return json(std::string(text));
    };
    // A save file is tolerated, a script is not (see set_string). An
    // unknown name or a legacy number that no longer names anything lands
    // on the fallback instead of refusing the whole file, because the
    // alternative is a player losing every other setting to one rename.
    field.check_json = [name = field.name](const json &j, std::string &err) {
      if (j.is_string() || j.is_number_integer()) return true;
      err = std::format("setting '{}': expected enum name, got {}", name,
                        j.type_name());
      return false;
    };
    field.set_json = [member, fallback, name = field.name](T &obj,
                                                            const json &j) {
      if (j.is_string()) {
        const std::string text = j.get<std::string>();
        if (auto value = magic_enum::enum_cast<M>(text)) {
          obj.*member = *value;
          return;
        }
        log_warn("setting '{}': unknown name '{}', using '{}'", name, text,
                 enum_name_or_empty(fallback));
      } else {
        // Written before enums had names. The number is read once, here,
        // and the next save writes the name it meant today.
        const auto number =
            static_cast<std::underlying_type_t<M>>(j.get<long long>());
        if (auto value = magic_enum::enum_cast<M>(number)) {
          obj.*member = *value;
          return;
        }
        log_warn("setting '{}': legacy number {} names nothing, using '{}'",
                 name, j.get<long long>(), enum_name_or_empty(fallback));
      }
      obj.*member = fallback;
    };
    field.set_string = [member, name = field.name](T &obj, std::string_view text,
                                                    std::string &err) {
      auto value = magic_enum::enum_cast<M>(text);
      if (!value) {
        err = std::format("setting '{}': unknown name '{}' (valid: {})", name,
                          text, enum_valid_names<M>());
        return false;
      }
      obj.*member = *value;
      return true;
    };
    field.to_string = [member, fallback](const T &obj) {
      const std::string_view text = enum_name_or_empty(obj.*member);
      return std::string(text.empty() ? enum_name_or_empty(fallback) : text);
    };
    return field;
  } else {
    (void)enum_fallback;

    static_assert(std::is_same_v<M, bool> || std::is_integral_v<M> ||
                      std::is_floating_point_v<M> ||
                      std::is_same_v<M, std::string>,
                  "setting_field supports bool, int, long, float, double, "
                  "std::string or enum members");
    SettingField<T> field;
    field.name = std::string(name);
    field.kind = detail::setting_kind_for<M>();
    field.to_json = [member](const T &obj) { return json(obj.*member); };
    field.check_json = [name = field.name, kind = field.kind](
                           const json &j, std::string &err) {
      const bool ok = (kind == SettingKind::Bool && j.is_boolean()) ||
                      (kind == SettingKind::Int && j.is_number_integer()) ||
                      (kind == SettingKind::Float && j.is_number()) ||
                      (kind == SettingKind::String && j.is_string());
      if (!ok)
        err = std::format("setting '{}': expected {}, got {}", name,
                          kind == SettingKind::Bool    ? "boolean"
                          : kind == SettingKind::Int   ? "integer"
                          : kind == SettingKind::Float ? "number"
                                                       : "string",
                          j.type_name());
      return ok;
    };
    field.set_json = [member](T &obj, const json &j) {
      obj.*member = j.get<M>();
    };
    field.set_string = [member, name = field.name](T &obj, std::string_view s,
                                                   std::string &err) {
      M value{};
      bool ok = true;
      if constexpr (std::is_same_v<M, bool>)
        ok = detail::parse_setting_bool(s, value);
      else if constexpr (std::is_same_v<M, std::string>)
        value = std::string(s);
      else
        ok = detail::parse_setting_number(s, value);
      if (!ok) {
        err = std::format("setting '{}': cannot parse '{}'", name, s);
        return false;
      }
      obj.*member = value;
      return true;
    };
    field.to_string = [member](const T &obj) {
      return detail::format_setting_value(obj.*member);
    };
    return field;
  }
}

template <typename T, typename... Fields>
std::vector<SettingField<T>> settings_fields(Fields... fields) {
  return {std::move(fields)...};
}

template <typename T>
const SettingField<T> *find_setting(const std::vector<SettingField<T>> &fields,
                                    std::string_view name) {
  for (const auto &field : fields)
    if (field.name == name) return &field;
  return nullptr;
}

template <typename T>
json settings_to_json(const T &obj,
                      const std::vector<SettingField<T>> &fields) {
  json j = json::object();
  for (const auto &field : fields) j[field.name] = field.to_json(obj);
  return j;
}

template <typename T>
bool settings_from_json(T &obj, const std::vector<SettingField<T>> &fields,
                        const json &j, std::string *error = nullptr) {
  if (!j.is_object()) {
    if (error) *error = std::format("settings: expected object, got {}",
                                    j.type_name());
    return false;
  }
  std::string err;
  for (const auto &field : fields) {
    if (j.contains(field.name) && !field.check_json(j.at(field.name), err)) {
      if (error) *error = err;
      return false;
    }
  }
  for (const auto &field : fields)
    if (j.contains(field.name)) field.set_json(obj, j.at(field.name));
  return true;
}

#if defined(AFTER_HOURS_ENABLE_E2E_TESTING)
template <typename T>
void register_setting_commands(SystemManager &sm,
                               const std::vector<SettingField<T>> &fields,
                               T &obj) {
  auto join_value = [](const testing::PendingE2ECommand &cmd) {
    std::string value = cmd.arg(1);
    for (size_t i = 2; i < cmd.args.size(); ++i) value += " " + cmd.arg(i);
    return value;
  };
  testing::register_command(
      sm, "set_setting",
      [&fields, &obj, join_value](testing::PendingE2ECommand &cmd) {
        if (!cmd.has_args(2)) {
          cmd.fail("set_setting requires: <name> <value>");
          return;
        }
        const auto *field = find_setting(fields, cmd.arg(0));
        if (!field) {
          cmd.fail(std::format("set_setting: unknown setting '{}'",
                               cmd.arg(0)));
          return;
        }
        std::string err;
        if (!field->set_string(obj, join_value(cmd), err)) {
          cmd.fail(err);
          return;
        }
        cmd.consume();
      });
  testing::register_command(
      sm, "expect_setting",
      [&fields, &obj, join_value](testing::PendingE2ECommand &cmd) {
        if (!cmd.has_args(2)) {
          cmd.fail("expect_setting requires: <name> <value>");
          return;
        }
        const auto *field = find_setting(fields, cmd.arg(0));
        if (!field) {
          cmd.fail(std::format("expect_setting: unknown setting '{}'",
                               cmd.arg(0)));
          return;
        }
        T probe = obj;
        std::string err;
        if (!field->set_string(probe, join_value(cmd), err)) {
          cmd.fail(err);
          return;
        }
        const std::string want = field->to_string(probe);
        const std::string got = field->to_string(obj);
        cmd.expect(got == want, std::format("setting '{}' is {}, expected {}",
                                            field->name, got, want));
      });
}
#endif

} // namespace afterhours
