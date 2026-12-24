#pragma once

#include "logging.h"

// Sokol backend cannot include the audio plugin; the plugin registers here.
namespace afterhours::audio_device {

struct Hooks {
  bool (*open)() = nullptr;  // open the device; true when it is ready
  void (*close)() = nullptr;
  bool (*ready)() = nullptr;
};

inline Hooks &hooks() {
  static Hooks registered;
  return registered;
}

inline bool register_hooks(Hooks device) {
  hooks() = device;
  return device.open != nullptr;
}

inline bool &opened_by_backend() {
  static bool owned = false;
  return owned;
}

inline bool open_requested(const char *what) {
  if (opened_by_backend())
    return true;
  const Hooks &device = hooks();
  if (!device.open) {
    log_warn("{} requested but no audio plugin is included: include "
             "src/plugins/sound_system.h (or audio_helpers.h) so the "
             "backend has a device to open",
             what);
    return false;
  }
  if (device.ready && device.ready())
    return true; // the game opened it; not ours to close
  if (!device.open())
    return false; // the device implementation logs why
  opened_by_backend() = true;
  return true;
}

inline void close_if_owned() {
  if (!opened_by_backend())
    return;
  opened_by_backend() = false;
  if (hooks().close)
    hooks().close();
}

} // namespace afterhours::audio_device
