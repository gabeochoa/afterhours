#pragma once

// The C seam between native_island.h and the platform unit that places
// the views. Light for the same reason the panel bridge is: the macOS
// side lives in the sokol implementation unit and must not be handed
// the UI plugin to set a frame.
//
// Logical points, y down from the top of the window's content, which is
// what layout published. The platform converts at its own edge.

#include <cstdint>

struct AhIslandRect {
  float x;
  float y;
  float width;
  float height;
};

struct AhIslandPlacement {
  void *view; // the app's NSView*, borrowed and never owned here
  const char *name;
  AhIslandRect rect;         // where layout put the node
  AhIslandRect visible_rect; // after clip and the window
  const AhIslandRect *occluders;
  int occluder_count;
  int layer;
  bool visible;
  bool focused;
};

extern "C" {

// Places every island in one call, so order against each other and the
// ones that went away are decided together rather than one view at a
// time. A null window is the sokol window. False when there is no window
// to place anything in.
bool ah_islands_place(void *native_window,
                      const AhIslandPlacement *placements, int count);
void ah_islands_detach_all();

} // extern "C"
