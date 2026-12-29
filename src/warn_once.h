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

#include "logging.h"

namespace log_detail {
template <typename Key> inline bool warn_gate(const void *site, Key key) {
  static std::set<std::pair<const void *, Key>> seen;
  return seen.insert({site, std::move(key)}).second;
}

// A key from parts, hashed in place: the frame-path callers were building
// "category#123" and "child in parent: reason" strings every frame to ask
// a set whether they had already said it.
inline std::uint64_t warn_hash(std::uint64_t h, std::string_view text) {
  for (unsigned char c : text) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h ^ 0xffULL;
}
inline std::uint64_t warn_hash(std::uint64_t h, std::uint64_t value) {
  return (h ^ (value + 0x9e3779b97f4a7c15ULL)) * 1099511628211ULL;
}
template <typename... Parts> inline std::uint64_t warn_key(Parts... parts) {
  std::uint64_t h = 1469598103934665603ULL;
  ((h = warn_hash(h, parts)), ...);
  return h;
}
} // namespace log_detail

// Expands log_warn at the call site rather than wrapping it, so it picks up
// whichever logging mode is in effect -- including the one a test substitutes
// via AFTER_HOURS_REPLACE_LOGGING.
#if (defined(AFTER_HOURS_LEAN_LOGGING) || !AFTER_HOURS_HAS_FORMAT) && \
    !defined(AFTER_HOURS_REPLACE_LOGGING)
// Lean logging prints nothing, so the gate, the set and the key expression
// are all compiled out -- a per-frame warn_once costs literally nothing.
#define warn_once(key, ...)                                                    \
  do {                                                                         \
  } while (0)
#define warn_once_parts(parts, ...)                                            \
  do {                                                                         \
  } while (0)
#else
#define warn_once(key, ...)                                                    \
  do {                                                                         \
    static const char afterhours_warn_site = 0;                                \
    if (::log_detail::warn_gate(&afterhours_warn_site, (key)))                 \
      log_warn(__VA_ARGS__);                                                   \
  } while (0)
// warn_once_parts((category, entity_id), "...", ...) -- parts are
// string_views or integers, hashed without allocating.
#define warn_once_parts(parts, ...)                                            \
  do {                                                                         \
    static const char afterhours_warn_site = 0;                                \
    if (::log_detail::warn_gate(&afterhours_warn_site,                         \
                                ::log_detail::warn_key parts))                 \
      log_warn(__VA_ARGS__);                                                   \
  } while (0)
#endif
