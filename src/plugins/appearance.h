#pragma once

// OS light/dark: a read-only query safe before any window, plus an opt-in
// observer. macOS via the ObjC runtime C API (no .mm, AppKit headers, or
// blocks); elsewhere Unknown, which must never overwrite a user choice.

#include <mutex>

#include "../frame_loop.h"
#include "../window_events.h"

#if defined(__APPLE__)
#include <objc/message.h>
#include <objc/runtime.h>
#endif

namespace afterhours {
namespace os {

#if defined(__APPLE__)
namespace detail {
inline id ns_string(const char *text) {
  using CStringSend = id (*)(id, SEL, const char *);
  const id string_class = (id)objc_getClass("NSString");
  if (!string_class) return nullptr;
  return ((CStringSend)objc_msgSend)(
      string_class, sel_registerName("stringWithUTF8String:"), text);
}
} // namespace detail
#endif

inline Appearance appearance() {
#if defined(__APPLE__)
  using IdSend = id (*)(id, SEL);
  using IdSendArg = id (*)(id, SEL, id);
  using BoolSendArg = bool (*)(id, SEL, id);
  const id defaults_class = (id)objc_getClass("NSUserDefaults");
  if (!defaults_class) return Appearance::Unknown;
  const id defaults = ((IdSend)objc_msgSend)(
      defaults_class, sel_registerName("standardUserDefaults"));
  const id style_key = detail::ns_string("AppleInterfaceStyle");
  if (!defaults || !style_key) return Appearance::Unknown;
  const id style =
      ((IdSendArg)objc_msgSend)(defaults, sel_registerName("stringForKey:"),
                                style_key);
  if (!style) return Appearance::Light;
  const bool dark = ((BoolSendArg)objc_msgSend)(
      style, sel_registerName("isEqualToString:"), detail::ns_string("Dark"));
  return dark ? Appearance::Dark : Appearance::Light;
#else
  return Appearance::Unknown;
#endif
}

inline bool dark_mode_enabled() { return appearance() == Appearance::Dark; }

namespace detail {

struct AppearanceObserverState {
  std::mutex mutex;
  // Same notification covers accent colour; unchanged must stay quiet.
  Appearance last = Appearance::Unknown;
  bool installed = false;
  void *observer = nullptr; // the retained Objective-C object, on macOS
};
inline AppearanceObserverState &appearance_observer_state() {
  static AppearanceObserverState s;
  return s;
}

inline bool publish_appearance_change(Appearance next) {
  if (next == Appearance::Unknown) return false;
  auto &s = appearance_observer_state();
  std::lock_guard lock(s.mutex);
  if (next == s.last) return false;
  s.last = next;
  window_events::Event e{window_events::Type::AppearanceChanged};
  e.appearance = next;
  // Push before requesting, or the woken frame drains too early.
  window_events::push(e);
  frame_loop::request_frame();
  return true;
}

// Notification carries no value; ask appearance().
inline bool handle_appearance_notification() {
  return publish_appearance_change(appearance());
}

#if defined(__APPLE__)
// A typo here fails silently.
inline constexpr const char *kAppearanceNotification =
    "AppleInterfaceThemeChangedNotification";

inline void appearance_notification_imp(id, SEL, id) {
  handle_appearance_notification();
}
#endif

} // namespace detail

/// Opt-in, idempotent, main thread. Install queues nothing; real flips
/// queue AppearanceChanged + a frame request via the main run loop.
/// False off macOS (no observer yet), without a warning.
inline bool install_appearance_observer() {
#if defined(__APPLE__)
  using IdSend = id (*)(id, SEL);
  using AddObserver = void (*)(id, SEL, id, SEL, id, id);
  auto &s = detail::appearance_observer_state();
  std::lock_guard lock(s.mutex);
  if (s.installed) return true;

  const Class ns_object = objc_getClass("NSObject");
  const id center_class = (id)objc_getClass("NSDistributedNotificationCenter");
  const id name = detail::ns_string(detail::kAppearanceNotification);
  if (!ns_object || !center_class || !name) return false;
  const id center =
      ((IdSend)objc_msgSend)(center_class, sel_registerName("defaultCenter"));
  if (!center) return false;

  const SEL changed = sel_registerName("afterhoursAppearanceChanged:");
  Class observer_class = objc_getClass("AfterhoursAppearanceObserver");
  if (!observer_class) {
    observer_class =
        objc_allocateClassPair(ns_object, "AfterhoursAppearanceObserver", 0);
    if (!observer_class) return false;
    class_addMethod(observer_class, changed,
                    (IMP)detail::appearance_notification_imp, "v@:@");
    objc_registerClassPair(observer_class);
  }
  const id observer = ((IdSend)objc_msgSend)(
      ((IdSend)objc_msgSend)((id)observer_class, sel_registerName("alloc")),
      sel_registerName("init"));
  if (!observer) return false;

  // Seed under the lock before registering; no run loop pumps in here.
  s.last = appearance();
  ((AddObserver)objc_msgSend)(center,
                              sel_registerName("addObserver:selector:name:"
                                               "object:"),
                              observer, changed, name, nullptr);
  // Center holds observers weakly; kept for the process.
  s.observer = (void *)observer;
  s.installed = true;
  return true;
#else
  return false;
#endif
}

} // namespace os
} // namespace afterhours
