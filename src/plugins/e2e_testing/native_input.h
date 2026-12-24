#pragma once

// Accessibility is preflighted (CGEventPost otherwise drops silently); native_mode takes a machine-wide cursor lock.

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

inline bool wants_full_cadence(bool script_running) {
  return script_running && !real_cadence();
}

namespace detail {
inline int lock_fd = -1;
inline bool cursor_down = false;
inline std::pair<float, float> cursor{0.f, 0.f};
} // namespace detail

inline void cg_mouse(int phase, float x, float y);
inline bool mode_on() { return test_input::detail::native_mode; }

inline std::optional<std::string> acquire_cursor() {
#if defined(__APPLE__)
  if (detail::lock_fd >= 0)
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
  detail::lock_fd = fd;
  return std::nullopt;
#else
  return std::string("the native input driver is macOS only");
#endif
}

inline void abort_gesture() {
#if defined(SOKOL_METAL)
  if (detail::cursor_down)
    cg_mouse(3, detail::cursor.first, detail::cursor.second);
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
  if (detail::lock_fd >= 0) {
    ::flock(detail::lock_fd, LOCK_UN);
    ::close(detail::lock_fd);
    detail::lock_fd = -1;
  }
#endif
}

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
  test_input::clear_queue();
  input_injector::reset_all();
  test_input::detail::test_mode = false;
  test_input::detail::native_mode = true;
  return std::nullopt;
}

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
  detail::cursor = {x, y};
  if (phase == 1)
    detail::cursor_down = true;
  if (phase == 3)
    detail::cursor_down = false;
#if defined(SOKOL_METAL)
  const auto at = to_window(x, y);
  metal_native_cg_mouse(phase, at.first, at.second);
#endif
}
inline bool cursor_down() { return detail::cursor_down; }
inline std::pair<float, float> cursor() { return detail::cursor; }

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
