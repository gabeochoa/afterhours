#pragma once

// key=value; keys [A-Za-z0-9_.-]+, first = splits, duplicate last wins.
// Blank/# lines dropped; only \\, \n, \r escaped, spaces exact.
// Malformed load changes nothing; typed reads strict/defaulted. No schema/migration.

#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "files.h"

namespace afterhours {

class LiteSettings {
public:
  LiteSettings() = default;
  explicit LiteSettings(std::map<std::string, std::string> values)
      : values_(std::move(values)) {}

  [[nodiscard]] static bool valid_key(std::string_view key) {
    if (key.empty())
      return false;
    for (const char c : key) {
      const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '_' || c == '.' ||
                      c == '-';
      if (!ok)
        return false;
    }
    return true;
  }

  bool set(std::string_view key, std::string_view value) {
    if (!valid_key(key))
      return false;
    values_[std::string(key)] = std::string(value);
    return true;
  }
  // Named: a bool overload would capture string literals.
  bool set_bool(std::string_view key, bool value) {
    return set(key, std::string_view{value ? "true" : "false"});
  }
  bool set_int(std::string_view key, std::int64_t value) {
    return set(key, std::to_string(value));
  }
  bool set_double(std::string_view key, double value) {
    if (!std::isfinite(value))
      return false;
    char buffer[64];
    const auto result =
        std::to_chars(buffer, buffer + sizeof(buffer), value);
    return result.ec == std::errc{} &&
           set(key, std::string_view(buffer, result.ptr));
  }

  [[nodiscard]] bool contains(std::string_view key) const {
    return values_.contains(std::string(key));
  }
  bool erase(std::string_view key) {
    return values_.erase(std::string(key)) != 0;
  }
  void clear() { values_.clear(); }
  [[nodiscard]] std::size_t size() const { return values_.size(); }
  [[nodiscard]] const std::map<std::string, std::string> &values() const {
    return values_;
  }

  [[nodiscard]] std::optional<std::string> get(std::string_view key) const {
    const auto it = values_.find(std::string(key));
    return it == values_.end() ? std::nullopt
                               : std::optional<std::string>{it->second};
  }
  [[nodiscard]] std::string get(std::string_view key,
                                std::string_view fallback) const {
    return get(key).value_or(std::string(fallback));
  }

  [[nodiscard]] bool get_bool(std::string_view key,
                              bool fallback = false) const {
    const auto value = get(key);
    if (!value)
      return fallback;
    if (*value == "true" || *value == "1" || *value == "yes" ||
        *value == "on")
      return true;
    if (*value == "false" || *value == "0" || *value == "no" ||
        *value == "off")
      return false;
    return fallback;
  }

  [[nodiscard]] std::int64_t get_int(std::string_view key,
                                     std::int64_t fallback = 0) const {
    return get_number(key, fallback);
  }

  [[nodiscard]] double get_double(std::string_view key,
                                  double fallback = 0.0) const {
    return get_number(key, fallback);
  }

  [[nodiscard]] std::string serialize() const {
    std::string out;
    for (const auto &[key, value] : values_) {
      out += key;
      out += '=';
      for (const char c : value) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        default: out += c; break;
        }
      }
      out += '\n';
    }
    return out;
  }

  // Unknown escapes are malformed; error gets the 1-based line.
  [[nodiscard]] static std::optional<LiteSettings>
  parse(std::string_view text, std::string *error = nullptr) {
    LiteSettings settings;
    std::size_t line_number = 0;
    while (!text.empty()) {
      ++line_number;
      const std::size_t newline = text.find('\n');
      std::string_view line = text.substr(0, newline);
      text = newline == std::string_view::npos
                 ? std::string_view{}
                 : text.substr(newline + 1);
      if (!line.empty() && line.back() == '\r')
        line.remove_suffix(1);
      if (line.empty() || line.front() == '#')
        continue;
      const auto fail = [&](std::string_view what) -> std::nullopt_t {
        if (error)
          *error = "line " + std::to_string(line_number) + ": " +
                   std::string(what);
        return std::nullopt;
      };
      const std::size_t equals = line.find('=');
      if (equals == std::string_view::npos)
        return fail("expected key=value");
      const std::string_view key = line.substr(0, equals);
      if (!valid_key(key))
        return fail("invalid key");
      std::string value;
      const std::string_view raw = line.substr(equals + 1);
      for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '\\') {
          value += raw[i];
          continue;
        }
        if (++i >= raw.size())
          return fail("trailing backslash");
        switch (raw[i]) {
        case '\\': value += '\\'; break;
        case 'n': value += '\n'; break;
        case 'r': value += '\r'; break;
        default: return fail("unknown escape");
        }
      }
      settings.values_[std::string(key)] = std::move(value);
    }
    return settings;
  }

  // Missing is a first run; unreadable/malformed leaves this untouched.
  bool load(const std::filesystem::path &path,
            std::string *error = nullptr) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
      values_.clear();
      return true;
    }
    const auto text = files::read_string(path);
    if (!text) {
      if (error)
        *error = "cannot read " + path.string();
      return false;
    }
    auto parsed = parse(*text, error);
    if (!parsed)
      return false;
    values_ = std::move(parsed->values_);
    return true;
  }

  [[nodiscard]] bool save(const std::filesystem::path &path) const {
    return files::write_string_atomic(path, serialize());
  }

private:
  template <typename T> T get_number(std::string_view key, T fallback) const {
    const auto value = get(key);
    if (!value)
      return fallback;
    T out{};
    const auto *end = value->data() + value->size();
    const auto result = std::from_chars(value->data(), end, out);
    return result.ec == std::errc{} && result.ptr == end && std::isfinite(out)
               ? out
               : fallback;
  }

  std::map<std::string, std::string> values_;
};

}
