// Plain C: the SOKOL_IMPL unit must not include graphics_common.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Same order as graphics::GraphicsAllocationKind.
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

struct metal_census_summary metal_graphics_census(
    void (*visit)(const struct metal_census_entry *entry, void *user),
    void *user);

// Records the last frame's numbers; a census must not acquire a drawable.
void metal_note_swapchain(const void *current_drawable,
                          const void *depth_stencil_texture,
                          const void *msaa_color_texture);

int metal_drawable_count_policy(int configured, bool live_resize,
                                bool third_during_live_resize);

void metal_set_drawable_policy(int configured, bool third_during_live_resize);

#ifdef __cplusplus
}
#endif
