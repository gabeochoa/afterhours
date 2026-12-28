#pragma once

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

void multi_tu_second_write_state();
MultiTuProbe multi_tu_second_probe();

void multi_tu_common_write_state();
MultiTuProbe multi_tu_common_probe();
