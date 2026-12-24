#pragma once

// Settings for a small game: one string-to-string file, no JSON.
//
// settings.h is the full service -- ECS component, callbacks, a compiled
// settings.cpp, and yyjson -- which is the right weight for a game with a
// settings screen and the wrong weight for one that remembers a volume, a
// last-used address, and whether the tutorial ran (pumpkin gap P). This
// header is that game: `key=value` lines a person can read and fix,
// written through files::write_string_atomic so a kill mid-save leaves
// the old file, and no .cpp or vendored parser on the link line.
//
// The format, stated once:
// - One `key=value` per line. Keys are [A-Za-z0-9_.-]+; the first '='
//   splits, so values may contain '='.
// - Blank lines and lines starting with '#' are ignored on load and are
//   not preserved on save. This is a settings file, not a document.
// - Values escape backslash, newline, and carriage return as \\, \n, \r,
//   so any string round-trips. Nothing else is escaped; spaces are kept
//   exactly, including at the ends.
// - A duplicate key takes the last line, the way a person editing the
//   file by appending expects.
// - A malformed line fails the whole load and leaves the in-memory
//   settings untouched. Half-loaded settings are how a typo becomes a
//   reset account.
//
// Typed reads are strict and defaulted: get_int on "12abc" is the
// default, not 12. There is no schema, version, or migration here on
// purpose -- that is the full settings service's job, and a game that
// needs it should move rather than grow this file.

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

  // False for a key the file format cannot spell. The value is not kept
  // under a mangled name.
  bool set(std::string_view key, std::string_view value) {
    if (!valid_key(key))
      return false;
    values_[std::string(key)] = std::string(value);
    return true;
  }
  // Named, not overloaded: set(key, "text") would prefer a bool
  // overload over string_view and store "true" for every string.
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
    const auto value = get(key);
    if (!value)
      return fallback;
    std::int64_t out = 0;
    const auto *begin = value->data();
    const auto *end = begin + value->size();
    const auto result = std::from_chars(begin, end, out);
    return result.ec == std::errc{} && result.ptr == end ? out : fallback;
  }

  [[nodiscard]] double get_double(std::string_view key,
                                  double fallback = 0.0) const {
    const auto value = get(key);
    if (!value)
      return fallback;
    double out = 0.0;
    const auto *begin = value->data();
    const auto *end = begin + value->size();
    const auto result = std::from_chars(begin, end, out);
    return result.ec == std::errc{} && result.ptr == end &&
                   std::isfinite(out)
               ? out
               : fallback;
  }

  // Sorted by key, because the file is meant to be read and diffed.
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

  // nullopt on any malformed line, with the 1-based line in *error when
  // asked. An unknown escape is malformed rather than a guess.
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

  // A missing file is a first run: empty settings, true. An unreadable
  // or malformed file is false and *this is left exactly as it was, so
  // a game can keep its defaults and tell the person.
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
  std::map<std::string, std::string> values_;
};

} // namespace afterhours
