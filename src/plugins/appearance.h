#pragma once

// The OS appearance (light/dark), for seeding an app's own theme choice on
// first run, plus an opt-in observer that reports later flips through the
// window_events queue. The query is read-only and safe to call before any
// window exists.
//
// macOS reads the AppleInterfaceStyle user default through the Objective-C
// runtime C API, following reduced_motion.h: afterhours is header-only, so
// no .mm translation unit is forced on consumers. The default is absent in
// light mode and "Dark" in dark mode, and the OS keeps it current when the
// appearance follows the Auto schedule. The observer is built the same way,
// with a runtime class and a plain C function for its method, so it needs no
// blocks and no AppKit headers either. Linking needs the Objective-C
// runtime, which macOS apps already pull in with AppKit. Windows reads
// AppsUseLightTheme, Linux GNOME's color-scheme; a desktop with neither
// stays Unknown, and callers must only seed when the app has no stored
// value yet, so Unknown never overwrites a user choice. The observer is
// macOS-only for now: elsewhere the query answers, but nothing reports a
// later flip.

#include <mutex>

#include "../frame_loop.h"
#include "../window_events.h"
#include "os_queries.h" // platform calls, and the ObjC runtime on macOS

namespace afterhours {
namespace os {

// Appearance itself is declared in window_events.h, because the event that
// carries it lives there.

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
#elif defined(_WIN32)
  const auto light = detail::win_personalize(L"AppsUseLightTheme");
  return !light ? Appearance::Unknown
                : *light ? Appearance::Light : Appearance::Dark;
#elif defined(__linux__)
  const auto scheme =
      detail::gsettings_get("org.gnome.desktop.interface color-scheme");
  if (!scheme)
    return Appearance::Unknown;
  if (scheme->find("prefer-dark") != std::string::npos)
    return Appearance::Dark;
  if (scheme->find("prefer-light") != std::string::npos ||
      scheme->find("default") != std::string::npos)
    return Appearance::Light;
  return Appearance::Unknown;
#else
  return Appearance::Unknown;
#endif
}

inline bool dark_mode_enabled() { return appearance() == Appearance::Dark; }

namespace detail {

struct AppearanceObserverState {
  std::mutex mutex;
  // The last value the observer saw, seeded at install. It is what makes a
  // notification that didn't actually change anything stay quiet, and
  // macOS does send those: the same distributed notification covers the
  // accent colour, so picking a new accent would otherwise repaint every
  // "System" app in the palette it already had.
  Appearance last = Appearance::Unknown;
  bool installed = false;
  void *observer = nullptr; // the retained Objective-C object, on macOS
};
inline AppearanceObserverState &appearance_observer_state() {
  static AppearanceObserverState s;
  return s;
}

// Queue `next` if it is a real change, then wake a frame for it. Split out
// from the notification handler so a test can drive the decision with both
// values instead of depending on whatever theme the machine happens to be
// in, and so the handler stays the two lines that ask and report.
inline bool publish_appearance_change(Appearance next) {
  if (next == Appearance::Unknown) return false;
  auto &s = appearance_observer_state();
  std::lock_guard lock(s.mutex);
  if (next == s.last) return false;
  s.last = next;
  window_events::Event e{window_events::Type::AppearanceChanged};
  e.appearance = next;
  // Push before requesting, in that order, so the frame the request wakes
  // can't drain the queue a moment too early and repaint in the old palette.
  // The request is the half that matters on demand: a continuous loop would
  // have seen the event anyway, while one that only draws when asked would
  // sit in the wrong theme until the pointer happened to move.
  window_events::push(e);
  frame_loop::request_frame();
  return true;
}

// What the observer does when macOS says the theme changed. The notification
// carries no value of its own, so the answer comes from the same query
// everyone else uses, which also means an event can never disagree with
// what appearance() would have said at that moment.
inline bool handle_appearance_notification() {
  return publish_appearance_change(appearance());
}

#if defined(__APPLE__)
// Spelled once here because a typo in it fails silently: the observer
// registers happily for a name nobody posts.
inline constexpr const char *APPEARANCE_NOTIFICATION =
    "AppleInterfaceThemeChangedNotification";

inline void appearance_notification_imp(id, SEL, id) {
  handle_appearance_notification();
}
#endif

} // namespace detail

/// Report later OS light/dark flips as window_events::AppearanceChanged.
///
/// Call it once, on the main thread, from wherever the app starts up; it is
/// idempotent, and calling it again leaves the one observer in place. The
/// install itself queues nothing, because the app has appearance() for the
/// value it starts in and a startup event would only look like a flip that
/// didn't happen. Each real change queues one event and requests a frame, so
/// an on-demand app repaints in the new palette without waiting for input.
/// An app that drains window_events::take() each frame already has the rest
/// of the wiring.
///
/// This is an explicit call rather than something the first appearance()
/// query or a backend does behind the app's back. Registering with the
/// distributed notification center reaches outside the process, and a query
/// an app makes to seed a setting on first run shouldn't quietly sign it up
/// for callbacks for the rest of its life. Backend init is no better: the
/// backends don't include this plugin, and an app that never offers "System"
/// shouldn't pay for an observer it won't read.
///
/// On macOS the notifications arrive through the main thread's run loop,
/// which the sokol and raylib window loops both pump, so a windowed app
/// needs nothing extra. A headless run with no run loop won't receive them.
/// The handler only touches the mutex-guarded queue and the frame request,
/// so it is safe wherever the run loop delivers it.
///
/// Returns whether an observer is now installed. Off macOS that's false:
/// appearance() answers on Windows and Linux, but there is no observer
/// there yet, so "System" can't follow a flip and the app should keep
/// whatever it seeded (or re-query on focus). Calling this unconditionally
/// at startup is still the
/// right thing to do, which is why the false doesn't also come with a warning.
inline bool install_appearance_observer() {
#if defined(__APPLE__)
  using IdSend = id (*)(id, SEL);
  using AddObserver = void (*)(id, SEL, id, SEL, id, id);
  auto &s = detail::appearance_observer_state();
  std::lock_guard lock(s.mutex);
  if (s.installed) return true;

  const Class ns_object = objc_getClass("NSObject");
  const id center_class = (id)objc_getClass("NSDistributedNotificationCenter");
  const id name = detail::ns_string(detail::APPEARANCE_NOTIFICATION);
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

  // Seed before registering, so a flip that lands during the registration is
  // compared against the value the app started in rather than Unknown. The
  // lock is held across both, and the handler takes the same lock, so a
  // delivery can't interleave with the seed. It can't deadlock either:
  // distributed notifications arrive through a run loop, and no run loop is
  // being pumped inside this call.
  s.last = appearance();
  ((AddObserver)objc_msgSend)(center,
                              sel_registerName("addObserver:selector:name:"
                                               "object:"),
                              observer, changed, name, nullptr);
  // Kept for the life of the process on purpose. The center holds observers
  // weakly, so letting this go would leave a registration pointing at a
  // dead object, and there is no uninstall to pair a release with.
  s.observer = (void *)observer;
  s.installed = true;
  return true;
#else
  return false;
#endif
}

} // namespace os
} // namespace afterhours
