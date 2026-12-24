#pragma once

// Light C seam, so the platform unit doesn't get the graphics headers and
// the public side doesn't get AppKit. Logical points, y down, throughout.

#include <cstdint>

struct AhPanelConfig {
  const char *title;
  int width;
  int height;
  int x; // -1 lets the platform place it
  int y;
  std::uint32_t flags;
};

enum AhPanelFlag : std::uint32_t {
  AH_PANEL_RESIZABLE = 1u << 0,
  AH_PANEL_CLOSABLE = 1u << 1,
  AH_PANEL_TAKES_KEYBOARD = 1u << 2,
  AH_PANEL_ALWAYS_ON_TOP = 1u << 3,
  AH_PANEL_JOINS_ALL_SPACES = 1u << 4,
};

enum AhPanelEventKind : int {
  AH_PANEL_MOUSE_MOVED = 1,
  AH_PANEL_MOUSE_DOWN,
  AH_PANEL_MOUSE_UP,
  AH_PANEL_MOUSE_DRAGGED,
  AH_PANEL_SCROLL,
  AH_PANEL_KEY_DOWN,
  AH_PANEL_KEY_UP,
  AH_PANEL_RESIZED,
  AH_PANEL_CLOSED,
  AH_PANEL_FOCUS_GAINED,
  AH_PANEL_FOCUS_LOST,
};

struct AhPanelEvent {
  int kind;
  float x;
  float y;
  float dx; // scroll
  float dy;
  int button;   // 0 left, 1 right, 2 middle
  int key_code; // platform key code; text is what it typed
  std::uint32_t modifiers; // AhPanelModifier
  int width;               // resized: logical content size
  int height;
  char text[32];
};

enum AhPanelModifier : std::uint32_t {
  AH_PANEL_SHIFT = 1u << 0,
  AH_PANEL_CONTROL = 1u << 1,
  AH_PANEL_ALT = 1u << 2,
  AH_PANEL_COMMAND = 1u << 3,
};

struct AhPanelGeometry {
  int width;  // logical points
  int height;
  float backing_scale;
  bool open;
  bool visible;
  bool key;
};

extern "C" {

void *ah_panel_open(const AhPanelConfig *config);
void ah_panel_close(void *panel); // also frees it
void ah_panel_set_visible(void *panel, bool visible);
void ah_panel_set_title(void *panel, const char *title);
void ah_panel_resize(void *panel, int width, int height);
AhPanelGeometry ah_panel_geometry(void *panel);
int ah_panel_poll(void *panel, AhPanelEvent *out, int capacity);
// The caller commits sokol first, or the pass hasn't reached the GPU.
bool ah_panel_present(void *panel, std::uint32_t sokol_image_id, int width,
                      int height);
void *ah_panel_native_window(void *panel);

} // extern "C"
