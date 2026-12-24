#pragma once

// One handle allowance for every text raster cache.
//
// A blurred label is two GPU images -- mask and blur -- and neither cache
// used to bound what one frame held: effects trimmed to 64 lines or 32MB
// with retired handles parked until the next pass, the stroke cache kept
// 32 and never drained its retired list at all, and nothing asked how
// many image, view or sampler slots existed. Hanabi put a halo under
// bare metadata and 124 distinct blurred lines in a drawn frame ran
// sokol's 256-slot pools dry, sg_make_image failing on labels a few
// dozen pixels wide (hanabi #672).
//
// Handles are the budget now, shared, with retired counted as spent
// because they are: a texture queued against a draw still holds its
// slots. Past the allowance a line draws as plain copies. A label losing
// its blur is a picture; a label losing its image is a failure the app
// cannot see coming.

#include <algorithm>
#include <cstddef>

namespace afterhours::ui::text_raster {

struct HandleStats {
  size_t allowance = 0;
  size_t live = 0;    // in a cache
  size_t retired = 0; // let go of, waiting for the next render pass
  size_t refused = 0; // claims past the allowance, since startup
};

namespace detail {

inline size_t default_allowance() {
#if defined(AFTER_HOURS_SOKOL)
  // A texture here is an image, a view and a sampler. Views keep sokol's
  // own 256 because apply_pool_sizes does not raise them. Half the
  // smallest pool is the text caches'; the rest is the app's, which is
  // the reserve a cache that cannot see the app has to leave by default.
  const size_t pools = std::min({static_cast<size_t>(AFTERHOURS_SG_IMAGE_POOL_SIZE),
                                 static_cast<size_t>(AFTERHOURS_SG_SAMPLER_POOL_SIZE),
                                 size_t{256}});
  return pools / 2;
#else
  // No fixed pool to derive from, so the same number sokol gets by
  // default: a screen should not change its text by changing backend.
  return 128;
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

inline bool can_claim(size_t handles) {
  return budget().spent + handles <= budget().allowance;
}

inline bool claim(size_t handles = 1) {
  if (!can_claim(handles)) {
    budget().refused += handles;
    return false;
  }
  budget().spent += handles;
  return true;
}

inline void note_refused(size_t handles) { budget().refused += handles; }

inline void release(size_t handles = 1) {
  budget().spent -= std::min(handles, budget().spent);
}

inline void retire_one() { budget().retired++; }

inline void release_retired(size_t handles) {
  budget().retired -= std::min(handles, budget().retired);
  release(handles);
}

} // namespace detail

// Textures the text caches may hold between them, live and retired
// together. An app with few textures of its own can raise it; one with
// many should lower it. Zero means no raster text at all, not unlimited.
inline void set_handle_allowance(size_t handles) {
  detail::budget().allowance = handles;
}

inline HandleStats handle_stats() {
  const auto &b = detail::budget();
  return {b.allowance, b.spent - std::min(b.spent, b.retired), b.retired,
          b.refused};
}

} // namespace afterhours::ui::text_raster
