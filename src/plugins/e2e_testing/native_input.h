#pragma once

// The harness half of the native input driver (gap #667).
//
// Injected input never meets AppKit, and a script could drag a tab all day
// while a person could not. What is here is the part that is not platform
// code: whether a script has handed input to the real window, the one cursor
// a machine has, whether the frame policy is being lent a favour, and the
// door the drag-source process comes in through. The CGEvents and the other
// process are in backends/sokol/window_macos.h.
//
// Two things a gate has to know before it runs, stated rather than
// discovered:
//
//   Accessibility. Posting at the HID tap needs the grant, and without it
//   CGEventPost is silently dropped -- a drag that moves nothing and a test
//   that fails somewhere downstream. can_post() is asked first and the
//   command fails saying so.
//
//   One cursor. A native gate cannot run beside anything else that moves
//   the pointer, on this machine or in another session on it. native_mode
//   takes a machine-wide lock and refuses, by name, if somebody else holds
//   it. It also puts the cursor back where it found it.
//
// Cadence is the third. A windowed script is usually driven at full cadence,
// because the runner ticks once per rendered frame and an idle policy would
// stretch a sixty-line script past the harness's wall clock. That favour is
// also a blindfold: a drag that only works while something else keeps the
// frames coming is a drag the reader watches snap back.
// AFTERHOURS_E2E_REAL_CADENCE=1 leaves the policy alone, and a host asks
// wants_full_cadence() instead of deciding for itself.

#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

#if defined(__APPLE__)
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include "../window_manager.h"
#include "test_input.h"

#if defined(SOKOL_METAL)
extern "C" int metal_native_has_window(void);
extern "C" void metal_native_window_size(int *width, int *height);
extern "C" void metal_native_activate(void);
extern "C" int metal_native_can_post(void);
extern "C" void metal_native_cg_mouse(int phase, float x, float y);
extern "C" void metal_native_restore_cursor(void);
extern "C" int metal_native_file_source_start(const char *paths, float x,
                                              float y);
extern "C" int metal_native_file_source_ready(void);
extern "C" int metal_native_file_source_finished(char *out, int cap);
extern "C" void metal_native_file_source_stop(void);
extern "C" int metal_native_drag_source_main(int argc, char *argv[]);
#endif

namespace afterhours::testing::native_input {

inline bool available() {
#if defined(SOKOL_METAL)
  return true;
#else
  return false;
#endif
}
inline bool has_window() {
#if defined(SOKOL_METAL)
  return metal_native_has_window() != 0;
#else
  return false;
#endif
}
inline bool can_post() {
#if defined(SOKOL_METAL)
  return metal_native_can_post() != 0;
#else
  return false;
#endif
}

inline bool real_cadence() {
  const char *v = std::getenv("AFTERHOURS_E2E_REAL_CADENCE");
  return v && *v && std::strcmp(v, "0") != 0;
}

/// Whether a running script may be lent full cadence. A host's frame policy
/// asks this rather than reading the environment itself, so the switch means
/// one thing in every app.
inline bool wants_full_cadence(bool script_running) {
  return script_running && !real_cadence();
}

namespace detail {
inline int &lock_fd() {
  static int fd = -1;
  return fd;
}
inline bool &cursor_down() {
  static bool down = false;
  return down;
}
inline std::pair<float, float> &cursor() {
  static std::pair<float, float> at{0.f, 0.f};
  return at;
}
} // namespace detail

inline void cg_mouse(int phase, float x, float y);
inline bool mode_on() { return test_input::detail::native_mode; }

/// Take the machine's cursor, or say who has it. Non-blocking on purpose: a
/// gate that waits for another gate's drag is a gate that times out somewhere
/// unhelpful, and the person reading it needs to know the machine was busy.
inline std::optional<std::string> acquire_cursor() {
#if defined(__APPLE__)
  if (detail::lock_fd() >= 0)
    return std::nullopt;
  const int fd =
      ::open("/tmp/afterhours-native-cursor.lock", O_CREAT | O_RDWR, 0644);
  if (fd < 0)
    return std::string("could not open the native cursor lock");
  if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
    ::close(fd);
    return std::string(
        "another native gate holds this machine's cursor "
        "(/tmp/afterhours-native-cursor.lock); there is one pointer, so "
        "these cannot run beside each other");
  }
  detail::lock_fd() = fd;
  return std::nullopt;
#else
  return std::string("the native input driver is macOS only");
#endif
}

/// Let go of whatever is held and put the pointer back, keeping the lock:
/// what a cancelled or timed-out command owes the machine.
inline void abort_gesture() {
#if defined(SOKOL_METAL)
  if (detail::cursor_down())
    cg_mouse(3, detail::cursor().first, detail::cursor().second);
  metal_native_file_source_stop();
  metal_native_restore_cursor();
#endif
}

inline void restore_cursor_position() {
#if defined(SOKOL_METAL)
  metal_native_restore_cursor();
#endif
}

inline void release_cursor() {
  abort_gesture();
#if defined(__APPLE__)
  if (detail::lock_fd() >= 0) {
    ::flock(detail::lock_fd(), LOCK_UN);
    ::close(detail::lock_fd());
    detail::lock_fd() = -1;
  }
#endif
}

/// Hand input to the real window, or take it back. Answers why not.
///
/// Leaving test mode is what makes the backend's own pointer the one that is
/// read; the visible-text registry keeps filling, because it is render data
/// and a native script's assertions are the whole reason to run one.
inline std::optional<std::string> set_mode(bool on) {
  if (!on) {
    release_cursor();
    test_input::detail::native_mode = false;
    test_input::detail::test_mode = true;
    return std::nullopt;
  }
  if (!available())
    return std::string(
        "native_mode needs the sokol/Metal backend: that is where the "
        "driver lives, and raylib has no Objective-C++ unit to put it in");
  if (!has_window())
    return std::string(
        "native_mode on needs a real window: this run is headless, and "
        "injected input is all a headless run can honestly be given");
  if (!can_post())
    return std::string(
        "this process cannot post CGEvents (no Accessibility grant), so a "
        "real drag would move nothing and fail somewhere downstream; grant "
        "it in System Settings > Privacy & Security > Accessibility, or "
        "run the gate on a machine that has");
  if (auto busy = acquire_cursor())
    return busy;
#if defined(SOKOL_METAL)
  metal_native_activate();
#endif
  // Drop anything the injected path was still holding, so a key held by a
  // previous command cannot colour what the real events produce.
  test_input::clear_queue();
  input_injector::reset_all();
  test_input::detail::test_mode = false;
  test_input::detail::native_mode = true;
  return std::nullopt;
}

/// Content space to the window's, through the letterbox a hit test uses.
inline std::pair<float, float> to_window(float x, float y) {
#if defined(SOKOL_METAL)
  int w = 0, h = 0;
  metal_native_window_size(&w, &h);
  if (w > 0 && h > 0) {
    const Vector2Type at =
        window_manager::content_to_window(Vector2Type{x, y}, w, h);
    return {at.x, at.y};
  }
#endif
  return {x, y};
}

// 0 move, 1 down, 2 dragged, 3 up, in content space.
inline void cg_mouse(int phase, float x, float y) {
  detail::cursor() = {x, y};
  if (phase == 1)
    detail::cursor_down() = true;
  if (phase == 3)
    detail::cursor_down() = false;
#if defined(SOKOL_METAL)
  const auto at = to_window(x, y);
  metal_native_cg_mouse(phase, at.first, at.second);
#endif
}
inline bool cursor_down() { return detail::cursor_down(); }
inline std::pair<float, float> cursor() { return detail::cursor(); }

inline bool file_source_start(const std::string &paths, float x, float y) {
#if defined(SOKOL_METAL)
  const auto at = to_window(x, y);
  return metal_native_file_source_start(paths.c_str(), at.first, at.second) !=
         0;
#else
  (void)paths;
  (void)x;
  (void)y;
  return false;
#endif
}
inline bool file_source_ready() {
#if defined(SOKOL_METAL)
  return metal_native_file_source_ready() != 0;
#else
  return false;
#endif
}
inline std::optional<std::string> file_source_finished() {
#if defined(SOKOL_METAL)
  char out[512] = {};
  if (!metal_native_file_source_finished(out, sizeof(out)))
    return std::nullopt;
  return std::string(out);
#else
  return std::nullopt;
#endif
}
inline void file_source_stop() {
#if defined(SOKOL_METAL)
  metal_native_file_source_stop();
#endif
}

/// The drag source is this executable, re-run. An app calls this first in
/// main and returns what it answers; without it a file drag has no other
/// process to drag from, and the source window would be the app itself
/// starting up a second time.
inline std::optional<int> maybe_run_drag_source(int argc, char *argv[]) {
  if (argc < 2 || std::strcmp(argv[1], "--afterhours-drag-source") != 0)
    return std::nullopt;
#if defined(SOKOL_METAL)
  return metal_native_drag_source_main(argc, argv);
#else
  return 2;
#endif
}

} // namespace afterhours::testing::native_input
