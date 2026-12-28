#include <afterhours/src/plugins/appearance.h>

#include <cstdio>
#include <string>

#if defined(__APPLE__)
#include <objc/message.h>
#include <objc/runtime.h>
#endif

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

int main() {
  printf("Running appearance tests...\n\n");

  using afterhours::os::Appearance;
  namespace os = afterhours::os;
  namespace events = afterhours::window_events;
  namespace frame_loop = afterhours::frame_loop;

  const Appearance first = os::appearance();
  const Appearance second = os::appearance();
  printf("  appearance: %s\n", first == Appearance::Dark    ? "Dark"
                               : first == Appearance::Light ? "Light"
                                                            : "Unknown");
  check(first == second, "the OS query is stable across calls");
  check(os::dark_mode_enabled() == (first == Appearance::Dark),
        "dark_mode_enabled agrees with appearance");
#if defined(__APPLE__)
  check(first != Appearance::Unknown, "macOS always resolves light or dark");
#elif defined(_WIN32) || defined(__linux__)
  // A registry key / GNOME key may genuinely be absent; Unknown is the
  // honest answer there, never a guessed Light.
  check(first == Appearance::Unknown || first == Appearance::Light ||
            first == Appearance::Dark,
        "windows/linux answer or say unknown");
#else
  check(first == Appearance::Unknown,
        "unsupported platforms report unknown appearance");
  check(!os::dark_mode_enabled(), "unknown appearance is not dark mode");
#endif

  // The decision the notification handler makes, driven with both values so
  // nothing here depends on whatever theme the machine happens to be in.
  events::clear();
  frame_loop::reset_stats();
  check(os::detail::publish_appearance_change(Appearance::Dark),
        "the first value the observer sees is a change");
  auto evs = events::take();
  check(evs.size() == 1 && evs[0].type == events::Type::AppearanceChanged &&
            evs[0].appearance == Appearance::Dark,
        "a flip queues one AppearanceChanged carrying the new value");
  check(frame_loop::consume_frame_request(),
        "a flip requests a frame, so an on-demand app repaints");

  check(!os::detail::publish_appearance_change(Appearance::Dark),
        "the same value again is not a change");
  check(events::take().empty() && !frame_loop::frame_requested(),
        "a notification that changed nothing queues nothing and wakes "
        "nothing");

  check(os::detail::publish_appearance_change(Appearance::Light),
        "flipping back is a change");
  evs = events::take();
  check(evs.size() == 1 && evs[0].appearance == Appearance::Light &&
            frame_loop::consume_frame_request(),
        "the event carries light and requests its frame");
  check(events::last_appearance() == Appearance::Light,
        "the queue remembers the last flip it saw");

  check(!os::detail::publish_appearance_change(Appearance::Unknown),
        "unknown is never published as a flip");
  check(events::take().empty() &&
            !os::detail::publish_appearance_change(Appearance::Light),
        "unknown doesn't clobber what the observer last saw either");

  events::clear();
  frame_loop::reset_stats();
#if defined(__APPLE__)
  check(os::install_appearance_observer(), "macOS installs an observer");
  check(events::take().empty() && !frame_loop::frame_requested(),
        "installing queues nothing, since the app starts from appearance()");
  void *observer = os::detail::appearance_observer_state().observer;
  check(observer != nullptr, "the observer object is kept alive");
  check(os::install_appearance_observer() &&
            os::detail::appearance_observer_state().observer == observer &&
            events::take().empty(),
        "installing again leaves the one observer in place");

  // This suite deliberately doesn't post the real distributed notification.
  // Posting AppleInterfaceThemeChangedNotification broadcasts to every app in
  // the login session, its delivery needs a session daemon and a pumped run
  // loop that a headless CI machine may not have, and it wouldn't prove the
  // name is spelled right anyway, because both sides would read the same
  // constant. The handler and the runtime-built method are the parts this
  // library owns, so those are what gets exercised here. A live post on a
  // real Mac was checked by hand and did arrive through the run loop.
  check(!os::detail::handle_appearance_notification() &&
            events::take().empty(),
        "a notification with no flip behind it stays quiet, which is what an "
        "accent-colour change looks like");

  const Appearance real = os::appearance();
  const Appearance other =
      real == Appearance::Dark ? Appearance::Light : Appearance::Dark;
  check(os::detail::publish_appearance_change(other),
        "the observer can be told the desktop was in the other palette");
  events::take();
  frame_loop::consume_frame_request();

  // Sending the registered selector to the registered object runs the class
  // pair and the C function behind it for real, which is the wiring a header
  // built on the runtime C API could silently get wrong. The handler then
  // asks the OS, so the event has to carry the machine's actual value
  // whichever one that is.
  using PerformSend = id (*)(id, SEL, SEL, id);
  ((PerformSend)objc_msgSend)(
      (id)observer, sel_registerName("performSelector:withObject:"),
      sel_registerName("afterhoursAppearanceChanged:"), nullptr);
  evs = events::take();
  check(evs.size() == 1 && evs[0].type == events::Type::AppearanceChanged &&
            evs[0].appearance == real,
        "the registered observer reports what appearance() says now");
  check(frame_loop::consume_frame_request(),
        "and it requests the repaint");
#else
  check(!os::install_appearance_observer(),
        "a platform with no observer says so rather than pretending");
  check(!os::install_appearance_observer() && events::take().empty() &&
            !frame_loop::frame_requested(),
        "and installing there stays a quiet no-op");
  // Windows/Linux may know the theme even without an observer, so tell the
  // state the real value first: the handler then has no flip to publish,
  // and an Unknown query publishes nothing either way.
  (void)os::detail::publish_appearance_change(os::appearance());
  events::take();
  frame_loop::consume_frame_request();
  check(!os::detail::handle_appearance_notification() &&
            events::take().empty(),
        "the handler publishes nothing without a flip");
#endif

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
