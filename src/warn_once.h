#pragma once

// One-shot diagnostics.
//
// A warning on a per-frame path prints every frame forever unless it is gated,
// which is why five different places had each grown their own guard -- two sets
// keyed differently, a static set, and two bools living on UIComponent.
//
//   warn_once(entity.id, "'{}' will never fire: ...", name);
//   warn_once(font_key, "No font registered for '{}'", font_key);
//
// `key` is what makes two reports distinct: an entity id, a font name, a value.
// Each call site gets its own gate, so the same key at two sites cannot silence
// one of them.
//
// Separate from logging.h on purpose. That header is on the ECS core path and
// goes out of its way to avoid heavy includes; this needs <set>.

#include <cstdint>
#include <set>
#include <string_view>
#include <utility>

#include "core/hash.h"
#include "logging.h"

namespace log_detail {
template <typename Key> inline bool warn_gate(const void *site, Key key) {
  static std::set<std::pair<const void *, Key>> seen;
  return seen.insert({site, std::move(key)}).second;
}

inline std::uint64_t warn_hash(std::uint64_t h, std::string_view text) {
  return afterhours::core_hash(
             {reinterpret_cast<const std::uint8_t *>(text.data()), text.size()},
             h) ^
         0xffULL;
}
inline std::uint64_t warn_hash(std::uint64_t h, std::uint64_t value) {
  return (h ^ (value + 0x9e3779b97f4a7c15ULL)) * afterhours::CORE_HASH_PRIME;
}
template <typename... Parts> inline std::uint64_t warn_key(Parts... parts) {
  std::uint64_t h = afterhours::CORE_HASH_OFFSET_BASIS;
  ((h = warn_hash(h, parts)), ...);
  return h;
}
} // namespace log_detail

// Expands log_warn at the call site rather than wrapping it, so it picks up
// whichever logging mode is in effect -- including the one a test substitutes
// via AFTER_HOURS_REPLACE_LOGGING.
#if (defined(AFTER_HOURS_LEAN_LOGGING) || !AFTER_HOURS_HAS_FORMAT) && \
    !defined(AFTER_HOURS_REPLACE_LOGGING)
#define warn_once(key, ...)                                                    \
  do {                                                                         \
  } while (0)
#else
#define warn_once(key, ...)                                                    \
  do {                                                                         \
    static const char afterhours_warn_site = 0;                                \
    if (::log_detail::warn_gate(&afterhours_warn_site, (key)))                 \
      log_warn(__VA_ARGS__);                                                   \
  } while (0)
#endif

// Lean warn_once discards its key, so parts aren't evaluated there either.
#define warn_once_parts(parts, ...)                                            \
  warn_once(::log_detail::warn_key parts, __VA_ARGS__)
