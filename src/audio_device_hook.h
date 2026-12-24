#pragma once

// The seam between a graphics backend that is asked for audio
// (Config::audio / RunConfig::audio) and the audio plugin that owns a
// device. Raylib needs no seam: its backend and its audio device are the
// same library. Sokol's backend cannot include plugins/audio_helpers.h --
// that would force the audio plugin, its decoders, and sokol_audio on
// every sokol consumer, including the ones that never make a sound -- so
// the plugin registers three function pointers here when it is included,
// and the backend asks this header instead.
//
// No registered hook is a real answer, not a missing device: it means the
// game asked for audio without including anything that can produce it,
// and the warning names the include rather than blaming the backend.

#include "logging.h"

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

// Whether the backend opened the device, as opposed to the game. Only
// what the backend opened is the backend's to close: a game that called
// InitAudioDevice() itself before run() keeps its device after cleanup.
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
