#pragma once
// What the files in multi_tu_test say to each other. No afterhours types in
// here, because the whole question is whether three separately compiled
// files agree about the library, and a shared header that included it would
// let them agree through this file instead.

#include <cstddef>

struct MultiTuProbe {
  const void *init_fn = nullptr;
  const void *render_texture = nullptr;
  const void *named_colour = nullptr;
  const void *shapes_texture = nullptr;
  const void *default_size = nullptr;
  int render_width = 0;
  int render_height = 0;
  int frame_count = 0;
  int render_scale = 0;
  unsigned long long context_epoch = 0;
  std::size_t component_id = 0;
  bool headless = false;
};

// multi_tu_second.cpp: graphics.h plus the drawing helpers, which is the
// second shim file rockbottom didn't write.
void multi_tu_second_write_state();
MultiTuProbe multi_tu_second_probe();

// multi_tu_common.cpp: graphics_common.h and nothing else from the library.
void multi_tu_common_write_state();
MultiTuProbe multi_tu_common_probe();
