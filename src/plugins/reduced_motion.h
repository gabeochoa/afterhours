#pragma once

// The OS reduced-motion accessibility setting, for seeding an app's own
// reduced_motion option on first run. Read-only and safe to call before any
// window exists.
//
// macOS reads NSWorkspace.accessibilityDisplayShouldReduceMotion through the
// Objective-C runtime C API, following gestures_macos.h: afterhours is
// header-only, so no .mm translation unit is forced on consumers.
// Link -framework AppKit; -lobjc/Foundation leave NSWorkspace unloaded.
// Other platforms return false; don't seed over a stored user choice.
//
// Optional: -DAFTER_HOURS_ENABLE_REDUCED_MOTION=0 drops the objc calls and
// the AppKit link cost. It defaults to 1, so today's behaviour is unchanged;
// reduced_motion_available() tells an opted-out build from a user who
// simply has reduced motion off.
#ifndef AFTER_HOURS_ENABLE_REDUCED_MOTION
#define AFTER_HOURS_ENABLE_REDUCED_MOTION 1
#endif

#if defined(__APPLE__) && AFTER_HOURS_ENABLE_REDUCED_MOTION
#include <objc/message.h>
#include <objc/runtime.h>
#endif

namespace afterhours {
namespace os {

inline constexpr bool reduced_motion_available() {
#if defined(__APPLE__) && AFTER_HOURS_ENABLE_REDUCED_MOTION
  return true;
#else
  return false;
#endif
}

inline bool reduced_motion_enabled() {
#if defined(__APPLE__) && AFTER_HOURS_ENABLE_REDUCED_MOTION
  using IdSend = id (*)(id, SEL);
  using BoolSend = bool (*)(id, SEL);
  const id workspace_class = (id)objc_getClass("NSWorkspace");
  if (!workspace_class)
    return false;
  const id workspace =
      ((IdSend)objc_msgSend)(workspace_class, sel_registerName("sharedWorkspace"));
  if (!workspace)
    return false;
  return ((BoolSend)objc_msgSend)(
      workspace, sel_registerName("accessibilityDisplayShouldReduceMotion"));
#else
  return false;
#endif
}

} // namespace os
} // namespace afterhours
