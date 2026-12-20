#pragma once

#include "harness.h"

#include <format>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace afterhours::testing {

struct CLIFlags;

struct CLIResult {
  E2EArgs e2e;
  bool help_requested = false;
  std::string error;
  std::string help_text;
  std::vector<std::string> positionals;

  bool ok() const { return error.empty(); }
  bool was_set(std::string_view name) const {
    return values.contains(canonical(name));
  }
  bool get_bool(std::string_view name) const { return get<bool>(name); }
  int get_int(std::string_view name) const { return get<int>(name); }
  float get_float(std::string_view name) const { return get<float>(name); }
  std::string get_string(std::string_view name) const {
    return get<std::string>(name);
  }

private:
  friend struct CLIFlags;
  using Value = std::variant<bool, int, float, std::string>;
  std::map<std::string, Value> defaults;
  std::map<std::string, std::string> aliases;
  std::map<std::string, Value> values;

  std::string canonical(std::string_view name) const {
    const auto it = aliases.find(std::string(name));
    return it == aliases.end() ? std::string(name) : it->second;
  }
  template <typename T> T get(std::string_view name) const {
    const std::string key = canonical(name);
    const auto declared = defaults.find(key);
    if (declared == defaults.end())
      throw std::logic_error(
          std::format("flag '{}' was never declared", name));
    const auto set = values.find(key);
    const Value &value = set == values.end() ? declared->second : set->second;
    if (!std::holds_alternative<T>(value))
      throw std::logic_error(std::format("flag '{}' has another type", name));
    return std::get<T>(value);
  }
};

struct CLIFlags {
  explicit CLIFlags(std::string program = "app", std::string description = {})
      : program(std::move(program)), description(std::move(description)) {}

  CLIFlags &bool_flag(std::string name, std::string help,
                      bool fallback = false, std::string alias = {}) {
    return declare({std::move(name), std::move(alias), std::move(help), "",
                    fallback});
  }
  CLIFlags &int_flag(std::string name, std::string help, int fallback = 0,
                     std::string alias = {}) {
    return declare({std::move(name), std::move(alias), std::move(help),
                    "<int>", fallback});
  }
  CLIFlags &float_flag(std::string name, std::string help,
                       float fallback = 0.f, std::string alias = {}) {
    return declare({std::move(name), std::move(alias), std::move(help),
                    "<float>", fallback});
  }
  CLIFlags &string_flag(std::string name, std::string help,
                        std::string fallback = {}, std::string alias = {}) {
    return declare({std::move(name), std::move(alias), std::move(help),
                    "<string>", std::move(fallback)});
  }

  std::string help_text() const {
    std::string out = std::format("Usage: {} [options]\n", program);
    if (!description.empty())
      out += std::format("\n{}\n", description);
    out += "\nOptions:\n  --help  Show this help\n";
    for (const auto &def : defs)
      out += std::format("  {}{}{}  {}{}\n",
                         def.alias.empty() ? "" : def.alias + ", ", def.name,
                         def.value_name.empty() ? "" : " " + def.value_name,
                         def.help, default_text(def));
    out += "\nE2E options:\n";
    for (const auto &spec : E2E_FLAG_SPECS)
      out += std::format("  {}{}  {}\n", spec.name,
                         spec.takes_value()
                             ? std::format(" {}", spec.value_name)
                             : "",
                         spec.help);
    return out;
  }

  CLIResult parse(int argc, char *argv[]) const {
    CLIResult result;
    result.help_text = help_text();
    result.error = declaration_error;
    for (const auto &def : defs) {
      result.defaults[def.name] = def.fallback;
      if (!def.alias.empty())
        result.aliases[def.alias] = def.name;
    }
    if (!result.error.empty())
      return result;

    bool positional_only = false;
    for (int i = 1; i < argc; ++i) {
      const std::string arg = argv[i];
      if (positional_only) {
        result.positionals.push_back(arg);
        continue;
      }
      if (arg == "--") {
        positional_only = true;
        continue;
      }
      if (arg.size() < 2 || arg[0] != '-') {
        result.positionals.push_back(arg);
        continue;
      }
      const auto eq = arg.find('=');
      const std::string key =
          eq == std::string::npos ? arg : arg.substr(0, eq);
      const auto take_value =
          [&](bool allow_empty) -> std::optional<std::string> {
        std::string value;
        if (eq != std::string::npos)
          value = arg.substr(eq + 1);
        else if (i + 1 < argc)
          value = argv[++i];
        else
          return std::nullopt;
        if (value.empty() && !allow_empty)
          return std::nullopt;
        return value;
      };

      if (key == "--help") {
        if (eq != std::string::npos) {
          result.error = "--help takes no value";
          return result;
        }
        result.help_requested = true;
        continue;
      }
      // One scan for both sets, so a game flag's value can't be claimed a
      // second time as a library flag, or the other way round.
      if (const auto *spec = find_e2e_flag(key)) {
        std::string value;
        if (spec->takes_value()) {
          const auto taken = take_value(false);
          if (!taken) {
            result.error = std::format("{} requires a value", key);
            return result;
          }
          value = *taken;
        }
        result.error = harness_detail::apply_e2e_flag(result.e2e, *spec, value);
        result.e2e.error = result.error;
        if (!result.error.empty())
          return result;
        continue;
      }
      const Def *def = find(key);
      if (!def) {
        result.error =
            std::format("unknown flag '{}'; run --help", key);
        return result;
      }
      if (std::holds_alternative<bool>(def->fallback)) {
        if (eq == std::string::npos) {
          result.values[def->name] = true;
          continue;
        }
        const std::string value = arg.substr(eq + 1);
        const auto parsed = parse_bool(value);
        if (!parsed) {
          result.error =
              std::format("{}: '{}' is not a bool", key, value);
          return result;
        }
        result.values[def->name] = *parsed;
        continue;
      }
      const bool text = std::holds_alternative<std::string>(def->fallback);
      const auto value = take_value(text);
      if (!value) {
        result.error = std::format("{} requires a value", key);
        return result;
      }
      if (text) {
        result.values[def->name] = *value;
      } else if (std::holds_alternative<int>(def->fallback)) {
        const auto parsed = harness_detail::parse_number<int>(*value);
        if (!parsed) {
          result.error = std::format("{}: '{}' is not an int", key, *value);
          return result;
        }
        result.values[def->name] = *parsed;
      } else {
        const auto parsed = harness_detail::parse_number<float>(*value);
        if (!parsed) {
          result.error = std::format("{}: '{}' is not a float", key, *value);
          return result;
        }
        result.values[def->name] = *parsed;
      }
    }
    return result;
  }

private:
  struct Def {
    std::string name;
    std::string alias;
    std::string help;
    std::string value_name;
    CLIResult::Value fallback;
  };
  std::string program;
  std::string description;
  std::vector<Def> defs;
  std::string declaration_error;

  const Def *find(std::string_view key) const {
    for (const auto &def : defs)
      if (def.name == key || (!def.alias.empty() && def.alias == key))
        return &def;
    return nullptr;
  }

  CLIFlags &declare(Def def) {
    for (const std::string &name : {def.name, def.alias}) {
      if (name.empty())
        continue;
      const bool reserved =
          name == "--help" || name == "--" || find_e2e_flag(name);
      if (name.size() < 2 || name[0] != '-' || reserved || find(name)) {
        if (declaration_error.empty())
          declaration_error = std::format(
              "flag '{}' can't be declared: it is malformed, already "
              "declared, --help, or a library e2e flag",
              name);
        return *this;
      }
    }
    defs.push_back(std::move(def));
    return *this;
  }

  static std::optional<bool> parse_bool(const std::string &value) {
    if (value == "true" || value == "1" || value == "yes" || value == "on")
      return true;
    if (value == "false" || value == "0" || value == "no" || value == "off")
      return false;
    return std::nullopt;
  }

  static std::string default_text(const Def &def) {
    return std::visit(
        [](const auto &value) -> std::string {
          using T = std::decay_t<decltype(value)>;
          if constexpr (std::is_same_v<T, std::string>)
            return value.empty() ? "" : std::format(" (default: {})", value);
          else if constexpr (std::is_same_v<T, bool>)
            return value ? " (default: true)" : "";
          else
            return std::format(" (default: {})", value);
        },
        def.fallback);
  }
};

} // namespace afterhours::testing
