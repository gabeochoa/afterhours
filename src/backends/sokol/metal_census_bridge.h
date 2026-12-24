// What the header-only sokol backend and the SOKOL_IMPL translation unit
// agree on about the graphics census.
//
// It is plain C on purpose. Reading Metal's allocatedSize for every buffer
// and image means walking sokol-gfx's private pools, which are only visible
// in the one translation unit that compiles sokol, and that unit does not
// include graphics_common.h -- a consumer may compile it without naming a
// backend at all, in which case config.h would default it to raylib inside a
// Metal file. So the census crosses as these structs and the backend turns it
// into graphics::GraphicsCensus.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The same order as graphics::GraphicsAllocationKind; the backend checks.
enum metal_census_kind {
  METAL_CENSUS_BUFFER = 0,
  METAL_CENSUS_IMAGE,
  METAL_CENSUS_UNIFORM_BUFFER,
  METAL_CENSUS_WINDOW_DRAWABLE,
  METAL_CENSUS_WINDOW_DEPTH,
  METAL_CENSUS_WINDOW_MSAA_COLOR
};

struct metal_census_entry {
  int kind;
  uint32_t id;
  int slot;
  uint64_t allocated_bytes;
  int width;
  int height;
  int sample_count;
  char use[48];
  char label[96];
};

struct metal_census_summary {
  bool available;
  uint64_t device_allocated_bytes;
  int drawable_count;
};

// Calls `visit` once per allocation, in pool order. Returns available=false
// where sokol-gfx is not up, rather than an empty census.
struct metal_census_summary metal_graphics_census(
    void (*visit)(const struct metal_census_entry *entry, void *user),
    void *user);

// The swapchain a frame is about to draw into, noted while the backend holds
// it. A census that asked the layer for currentDrawable would acquire a
// drawable to look at one, which is a side effect no measurement should have,
// and retaining the one a frame used would keep it out of the layer's queue.
// So this records the numbers -- allocatedSize, size, samples -- and the
// census reports the last frame's window textures from them.
void metal_note_swapchain(const void *current_drawable,
                          const void *depth_stencil_texture,
                          const void *msaa_color_texture);

// The drawable count a window should have, in and out of a live resize.
// `configured` is 0 for the layer's default, which needs no policy at all.
int metal_drawable_count_policy(int configured, bool live_resize,
                                bool third_during_live_resize);

// Records what the caller asked for and installs the live-resize observers
// that raise the count for a drag and lower it again afterwards. Safe to call
// before the window exists: the observers look the window up when they fire.
void metal_set_drawable_policy(int configured, bool third_during_live_resize);

#ifdef __cplusplus
}
#endif
