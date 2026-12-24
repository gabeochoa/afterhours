#pragma once

// Shared GPU-handle budget for the text raster caches; retired handles
// still hold their slots until the next pass, so they count as spent.

#include <algorithm>
#include <cstddef>

namespace afterhours::ui::text_raster {

struct HandleStats {
  size_t allowance = 0;
  size_t live = 0;
  size_t retired = 0; // waiting for the next render pass
  size_t refused = 0; // since startup
};

namespace detail {

inline size_t default_allowance() {
#if defined(AFTER_HOURS_SOKOL)
  // Half the smallest pool (views keep sokol's 256); the rest is the app's.
  const size_t pools = std::min({static_cast<size_t>(AFTERHOURS_SG_IMAGE_POOL_SIZE),
                                 static_cast<size_t>(AFTERHOURS_SG_SAMPLER_POOL_SIZE),
                                 size_t{256}});
  return pools / 2;
#else
  return 128; // sokol's default, so text doesn't change by backend
#endif
}

struct Budget {
  size_t allowance = default_allowance();
  size_t spent = 0;
  size_t retired = 0;
  size_t refused = 0;
};

inline Budget &budget() {
  static Budget state;
  return state;
}

// Records the refusal when it says no.
inline bool admit(size_t handles) {
  if (budget().spent + handles <= budget().allowance)
    return true;
  budget().refused += handles;
  return false;
}

inline bool claim() {
  if (!admit(1))
    return false;
  budget().spent++;
  return true;
}

inline void release(size_t handles) {
  budget().spent -= std::min(handles, budget().spent);
}

inline void retire_one() { budget().retired++; }

inline void release_retired(size_t handles) {
  budget().retired -= std::min(handles, budget().retired);
  release(handles);
}

// One claimed handle, released on destruction in whichever state it's in.
struct Claim {
  bool held = false;
  bool retired = false;
  ~Claim() {
    if (!held) return;
    if (retired) release_retired(1);
    else release(1);
  }
  bool acquire() { return held = claim(); }
  void retire() {
    if (held && !retired) { retired = true; retire_one(); }
  }
};

} // namespace detail

// Zero disables raster text; it doesn't mean unlimited.
inline void set_handle_allowance(size_t handles) {
  detail::budget().allowance = handles;
}

inline HandleStats handle_stats() {
  const auto &b = detail::budget();
  return {b.allowance, b.spent - std::min(b.spent, b.retired), b.retired,
          b.refused};
}

} // namespace afterhours::ui::text_raster
