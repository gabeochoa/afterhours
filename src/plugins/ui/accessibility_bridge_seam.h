#pragma once

// The C seam between accessibility_bridge.h and the platform unit that
// talks to assistive technology. Light for the same reason the native
// island bridge is: the macOS side lives in an Objective-C++ unit (the
// sokol implementation unit, or one .mm of the app's own) and must not be
// handed the UI plugin to set a label.
//
// Frames are logical points, y down from the top of the window's content,
// already clipped to what is on screen. The platform converts at its own
// edge. Identity is an entity handle packed into 64 bits (slot and
// generation), so an object the platform is holding still names the
// widget it was made for after that slot has been recycled, and it names
// nothing at all rather than whatever widget took the slot.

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
  int role;        // AhAtRole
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

// What one sync actually did to the platform's objects. A frame where
// nothing changed reads zero across the board, which is the point: an
// immediate-mode tree is rebuilt sixty times a second and assistive
// technology must not be told the screen was rebuilt with it.
struct AhAtSyncStats {
  int added = 0;
  int removed = 0;
  int updated = 0; // objects whose role, words, frame or flags changed
  int value_notifications = 0;
  int focus_notifications = 0;
  int layout_notifications = 0;
};

// Queues an action for the next publish. False when the identity is not
// in the published tree or the element does not offer that action.
using AhAtActionFn = bool (*)(uint64_t identity, int action);

// Whether an adapter is in this binary. Sokol on Metal compiles it in its
// implementation unit, so those consumers say nothing. Raylib has no
// implementation unit: an app there defines
// AFTER_HOURS_ENABLE_MACOS_ACCESSIBILITY, adds one .mm that includes
// accessibility_bridge_macos.h, and passes raylib::GetWindowHandle() itself.
// Everywhere else apply() is false rather than a link error -- a weak
// import would have been neater, and it doesn't resolve that way for a
// symbol no library provides.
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
