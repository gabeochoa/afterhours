#pragma once

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "save_envelope.h"

namespace afterhours::saves {

enum class BestDirection { Higher, Lower };

struct ProgressResult;

// Flags, counters, bests, badges, and unlocks under stable string keys, so
// a small game persists progress without owning a file format. Values are
// integers; store a time in milliseconds or a distance in centimetres.
// A key has one kind for its whole life, and a call for another kind
// refuses rather than reinterpreting what was saved.
class ProgressStore {
public:
  bool set_flag(std::string_view key, bool value) {
    return put(key, Kind::Flag, value ? 1 : 0);
  }
  [[nodiscard]] bool flag(std::string_view key, bool fallback = false) const {
    const Entry *entry = find(key, Kind::Flag);
    return entry ? entry->value != 0 : fallback;
  }

  bool set_counter(std::string_view key, std::int64_t value) {
    return put(key, Kind::Counter, value);
  }
  [[nodiscard]] std::int64_t counter(std::string_view key,
                                     std::int64_t fallback = 0) const {
    const Entry *entry = find(key, Kind::Counter);
    return entry ? entry->value : fallback;
  }
  // Returns the new value, or nullopt when the key isn't a counter.
  std::optional<std::int64_t> add_counter(std::string_view key,
                                          std::int64_t delta = 1) {
    if (!contains(key) && !set_counter(key, 0))
      return std::nullopt;
    Entry *entry = find(key, Kind::Counter);
    if (!entry)
      return std::nullopt;
    constexpr std::int64_t MAX = std::numeric_limits<std::int64_t>::max();
    constexpr std::int64_t MIN = std::numeric_limits<std::int64_t>::min();
    if (delta > 0 && entry->value > MAX - delta)
      entry->value = MAX;
    else if (delta < 0 && entry->value < MIN - delta)
      entry->value = MIN;
    else
      entry->value += delta;
    return entry->value;
  }

  // True only when the best improved; the first result always counts.
  bool record_best(std::string_view key, std::int64_t value,
                   BestDirection direction = BestDirection::Higher) {
    const Kind kind =
        direction == BestDirection::Higher ? Kind::BestHigher : Kind::BestLower;
    if (!contains(key))
      return put(key, kind, value);
    Entry *entry = find(key, kind);
    if (!entry)
      return false;
    const bool improved = direction == BestDirection::Higher
                              ? value > entry->value
                              : value < entry->value;
    if (improved)
      entry->value = value;
    return improved;
  }
  [[nodiscard]] std::optional<std::int64_t> best(std::string_view key) const {
    const auto it = entries.find(key);
    if (it == entries.end() ||
        (it->second.kind != Kind::BestHigher &&
         it->second.kind != Kind::BestLower))
      return std::nullopt;
    return it->second.value;
  }

  // True only the first time, which is when a game shows its notice.
  bool earn_badge(std::string_view key) { return earn(key, Kind::Badge); }
  [[nodiscard]] bool has_badge(std::string_view key) const {
    return find(key, Kind::Badge) != nullptr;
  }
  bool unlock(std::string_view key) { return earn(key, Kind::Unlock); }
  [[nodiscard]] bool unlocked(std::string_view key) const {
    return find(key, Kind::Unlock) != nullptr;
  }

  [[nodiscard]] bool contains(std::string_view key) const {
    return entries.contains(key);
  }
  [[nodiscard]] std::size_t size() const { return entries.size(); }
  bool erase(std::string_view key) {
    return entries.erase(std::string(key)) != 0;
  }
  bool operator==(const ProgressStore &) const = default;

  // A checksummed save envelope; write it with files::write_string_atomic
  // natively, or hand it to whatever storage the web host provides.
  [[nodiscard]] std::string encode(std::int64_t written_at) const {
    std::string payload = "afterhours-progress/1\n";
    for (const auto &[key, entry] : entries) {
      payload += kind_name(entry.kind);
      payload += ' ';
      payload += key;
      if (entry.kind != Kind::Badge && entry.kind != Kind::Unlock) {
        payload += ' ';
        payload += std::to_string(entry.value);
      }
      payload += '\n';
    }
    return encode_envelope(payload, written_at);
  }

  // All or nothing: any malformed line refuses the whole store.
  static ProgressResult decode(std::string_view text);
  static ProgressResult decode(const Envelope &envelope);

private:
  enum class Kind { Flag, Counter, BestHigher, BestLower, Badge, Unlock };
  struct Entry {
    Kind kind;
    std::int64_t value;
    bool operator==(const Entry &) const = default;
  };

  static bool valid_key(std::string_view key) {
    if (key.empty() || key.size() > 128)
      return false;
    for (unsigned char c : key)
      if (c <= ' ' || c == 0x7F || c == '=')
        return false;
    return true;
  }
  static std::string_view kind_name(Kind kind) {
    switch (kind) {
    case Kind::Flag:
      return "flag";
    case Kind::Counter:
      return "counter";
    case Kind::BestHigher:
      return "best-higher";
    case Kind::BestLower:
      return "best-lower";
    case Kind::Badge:
      return "badge";
    case Kind::Unlock:
      return "unlock";
    }
    return "flag";
  }
  static std::optional<Kind> kind_from_name(std::string_view name) {
    for (Kind kind : {Kind::Flag, Kind::Counter, Kind::BestHigher,
                      Kind::BestLower, Kind::Badge, Kind::Unlock})
      if (kind_name(kind) == name)
        return kind;
    return std::nullopt;
  }

  Entry *find(std::string_view key, Kind kind) {
    const auto it = entries.find(key);
    return it != entries.end() && it->second.kind == kind ? &it->second
                                                           : nullptr;
  }
  const Entry *find(std::string_view key, Kind kind) const {
    const auto it = entries.find(key);
    return it != entries.end() && it->second.kind == kind ? &it->second
                                                           : nullptr;
  }
  bool put(std::string_view key, Kind kind, std::int64_t value) {
    if (!valid_key(key))
      return false;
    if (Entry *entry = find(key, kind)) {
      entry->value = value;
      return true;
    }
    if (contains(key))
      return false;
    entries.emplace(std::string(key), Entry{kind, value});
    return true;
  }
  bool earn(std::string_view key, Kind kind) {
    return !contains(key) && put(key, kind, 1);
  }

  std::map<std::string, Entry, std::less<>> entries;
};

struct ProgressResult {
  EnvelopeStatus status = EnvelopeStatus::Malformed;
  std::optional<ProgressStore> store;
  std::int64_t written_at = 0;
  [[nodiscard]] bool ok() const { return status == EnvelopeStatus::Ok; }
};

inline ProgressResult ProgressStore::decode(std::string_view text) {
  const EnvelopeResult envelope = decode_envelope(text);
  if (!envelope.ok())
    return {envelope.status, std::nullopt, 0};
  return decode(*envelope.envelope);
}

inline ProgressResult ProgressStore::decode(const Envelope &envelope) {
  std::string_view payload = envelope.payload;
  constexpr std::string_view MAGIC = "afterhours-progress/1\n";
  if (!payload.starts_with(MAGIC))
    return {};
  payload.remove_prefix(MAGIC.size());
  ProgressStore store;
  while (!payload.empty()) {
    const std::size_t newline = payload.find('\n');
    if (newline == std::string_view::npos)
      return {};
    const std::string_view line = payload.substr(0, newline);
    payload.remove_prefix(newline + 1);
    const std::size_t first = line.find(' ');
    if (first == std::string_view::npos)
      return {};
    const auto kind = kind_from_name(line.substr(0, first));
    std::string_view rest = line.substr(first + 1);
    const std::size_t second = rest.find(' ');
    const std::string_view key = rest.substr(0, second);
    if (!kind || !valid_key(key) || store.contains(key))
      return {};
    if (*kind == Kind::Badge || *kind == Kind::Unlock) {
      if (second != std::string_view::npos || !store.put(key, *kind, 1))
        return {};
      continue;
    }
    if (second == std::string_view::npos)
      return {};
    const auto value =
        detail::parse_number<std::int64_t>(rest.substr(second + 1));
    if (!value ||
        (*kind == Kind::Flag && *value != 0 && *value != 1) ||
        !store.put(key, *kind, *value))
      return {};
  }
  return {EnvelopeStatus::Ok, store, envelope.written_at};
}

} // namespace afterhours::saves
