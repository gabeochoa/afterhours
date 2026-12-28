#pragma once

// Logical points, y down from the content top; the platform converts.

struct AhIslandRect {
  float x;
  float y;
  float width;
  float height;
};

struct AhIslandPlacement {
  void *view;
  const char *name;
  AhIslandRect rect;
  AhIslandRect visible_rect;
  const AhIslandRect *occluders;
  int occluder_count;
  int layer;
  bool visible;
  bool focused;
};

extern "C" {

bool ah_islands_place(void *native_window,
                      const AhIslandPlacement *placements, int count);
void ah_islands_detach_all();

} // extern "C"
