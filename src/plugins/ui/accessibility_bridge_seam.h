#pragma once

// C seam to the platform unit; frames are clipped, y-down logical points.

#include <cstdint>

enum AhAtRole {
  AH_AT_TEXT,
  AH_AT_BUTTON,
  AH_AT_CHECKBOX,
  AH_AT_RADIO,
  AH_AT_SLIDER,
  AH_AT_SWITCH,
  AH_AT_STEPPER,
  AH_AT_DROPDOWN,
  AH_AT_TEXT_INPUT,
  AH_AT_GROUP,
  AH_AT_IMAGE,
  AH_AT_PROGRESS,
  AH_AT_TAB_GROUP,
  AH_AT_LINK,
};

enum AhAtAction {
  AH_AT_PRESS,
  AH_AT_INCREMENT,
  AH_AT_DECREMENT,
  AH_AT_FOCUS,
};

enum AhAtTarget {
  AH_AT_WINDOW, // an NSWindow*, or null for the backend's own window
  AH_AT_VIEW,   // an NSView* the canvas is drawn in
};

struct AhAtElement {
  uint64_t identity;
  uint64_t parent; // 0 sits directly in the view
  int role;
  const char *name;
  const char *value;
  const char *description;
  const char *identifier;
  float x;
  float y;
  float width;
  float height;
  bool enabled;
  bool focused;
  bool pressable;
  bool adjustable;
  bool focusable;
};

struct AhAtSyncStats {
  int added = 0;
  int removed = 0;
  int updated = 0;
  int value_notifications = 0;
  int focus_notifications = 0;
  int layout_notifications = 0;
};

// Queues an action; false if unknown or not offered.
using AhAtActionFn = bool (*)(uint64_t identity, int action);

// Raylib has no impl unit, so its apps define the macro and add one .mm.
#if defined(__APPLE__) &&                                                      \
    (defined(SOKOL_METAL) || defined(AFTER_HOURS_ENABLE_MACOS_ACCESSIBILITY))
#define AFTER_HOURS_AT_MACOS 1
#endif

extern "C" {

bool ah_at_sync(void *native_target, int target_kind,
                const AhAtElement *elements, int count,
                AhAtActionFn on_action, AhAtSyncStats *stats);

void ah_at_detach();

} // extern "C"
