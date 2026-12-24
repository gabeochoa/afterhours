// What the backend actually did, and why it wouldn't.
//
// "Headless" means different things on every backend here. graphics::init
// on raylib makes an offscreen GL context, graphics::run on raylib just
// skips the window and makes no GPU at all, sokol creates a Metal device
// either way, and the none backend records draw calls. A test that asks
// for offscreen rendering and gets one of the quieter answers still passes
// today, which is worse than failing: it stops testing the thing it names.
//
// So capabilities() answers from live backend state -- the window that
// exists, the device that was created, the font that's loaded -- rather
// than from the macros the build happened to use, and a caller states what
// it needs to get a named refusal listing what's missing. The header stays
// light on purpose: the sound system and the e2e input injector register
// probes here, and neither should have to pull in the graphics backend to
// do it.
#pragma once

#include "config.h"

#if __has_include(<expected>)
#include <expected>
#if defined(__cpp_lib_expected)
namespace ah_std = std;
#else
#include "../expected.hpp"
namespace ah_std = tl;
#endif
#else
#include "../expected.hpp"
namespace ah_std = tl;
#endif

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace afterhours::graphics {

enum class DisplayMode { Windowed, Headless };

enum class CapabilityStatus { Available, Unavailable, Unknown };

// One capability and the reason behind it, because "audio: no" sends the
// reader hunting while "audio is switched off" doesn't. Unknown is a real
// answer: a backend that can't tell shouldn't guess, and a requirement
// treats unknown as missing.
struct Capability {
  CapabilityStatus status = CapabilityStatus::Unknown;
  std::string reason;

  bool available() const {
    return status == CapabilityStatus::Available;
  }
  static Capability yes(std::string why = {}) {
    return {CapabilityStatus::Available, std::move(why)};
  }
  static Capability no(std::string why) {
    return {CapabilityStatus::Unavailable, std::move(why)};
  }
  static Capability unknown(std::string why) {
    return {CapabilityStatus::Unknown, std::move(why)};
  }
};

// A snapshot. capabilities() rebuilds it from live state every call, so
// the way to keep it fresh is to ask again -- the audio switch, a
// text-measure function, and a loaded font can all change the answer
// halfway through a run, and a copy taken at init won't notice.
struct BackendCapabilities {
  // "raylib", "sokol", "none", or "unregistered" when nothing registered
  // a backend in this process.
  std::string backend = "unregistered";
  bool initialized = false;
  // The mode the backend entered, where a session is active. The window
  // capability below is the one that says whether a window came with it.
  std::optional<DisplayMode> display;
  Capability window;
  Capability gpu;
  // A render target the backend can draw into and read back, which isn't
  // the same question as whether a GPU exists: raylib's run() creates
  // neither, and its windowed init creates both.
  Capability offscreen_render;
  // Sound can reach a device. Recording what would have played doesn't
  // count, so the sound system's switch turns this off.
  Capability audio;
  // Measurement from real glyph advances for the font the library would
  // measure with by default. An estimate, however deterministic, isn't it.
  Capability real_text_metrics;
  Capability synthetic_input;
};

struct BackendRequirements {
  std::optional<DisplayMode> display;
  bool window = false;
  bool gpu = false;
  bool offscreen_render = false;
  bool audio = false;
  bool real_text_metrics = false;
  bool synthetic_input = false;

  bool any() const {
    return display || window || gpu || offscreen_render || audio ||
           real_text_metrics || synthetic_input;
  }
  // What a rendering test wants: a real GPU target and no window, with no
  // quieter mode accepted in its place.
  static BackendRequirements offscreen_test() {
    BackendRequirements req;
    req.display = DisplayMode::Headless;
    req.gpu = true;
    req.offscreen_render = true;
    return req;
  }
};

struct InitFailure {
  enum class Kind {
    InvalidConfig,
    NoBackend,
    UnsupportedMode,
    WindowCreationFailed,
    DeviceCreationFailed,
    OffscreenTargetFailed,
    ReinitializationRefused,
    RequirementsUnmet,
    // A backend registered only the old bool init, so false is all it said.
    BackendFailed,
  };
  Kind kind = Kind::BackendFailed;
  std::string message;
  // For RequirementsUnmet: each capability that wasn't there, with why.
  std::vector<std::string> missing;
  // What the backend had when it refused, where that's known.
  std::optional<BackendCapabilities> capabilities;
};

inline std::string describe(const BackendCapabilities &caps) {
  const auto line = [](const char *name, const Capability &cap) {
    const char *status = cap.status == CapabilityStatus::Available ? "yes"
                         : cap.status == CapabilityStatus::Unavailable
                             ? "no"
                             : "unknown";
    return std::string(name) + "=" + status +
           (cap.reason.empty() ? "" : " (" + cap.reason + ")");
  };
  std::string out = caps.backend + (caps.initialized ? " " : " uninitialized ");
  out += caps.display ? (*caps.display == DisplayMode::Headless ? "headless"
                                                                  : "windowed")
                      : "no session";
  out += ": " + line("window", caps.window);
  out += ", " + line("gpu", caps.gpu);
  out += ", " + line("offscreen", caps.offscreen_render);
  out += ", " + line("audio", caps.audio);
  out += ", " + line("real text", caps.real_text_metrics);
  out += ", " + line("synthetic input", caps.synthetic_input);
  return out;
}

// Nullopt when the report covers everything the caller asked for.
inline std::optional<InitFailure>
check_requirements(const BackendRequirements &req,
                   const BackendCapabilities &caps) {
  std::vector<std::string> missing;
  if (req.display && caps.display != req.display) {
    missing.push_back(
        std::string("display mode ") +
        (*req.display == DisplayMode::Headless ? "headless" : "windowed") +
        (caps.display ? " (the backend is in the other one)"
                      : " (no session is active)"));
  }
  const auto want = [&](bool required, const char *name,
                        const Capability &cap) {
    if (!required || cap.available())
      return;
    std::string line = name;
    if (cap.status == CapabilityStatus::Unknown)
      line += " (unknown";
    if (!cap.reason.empty())
      line += (line == name ? " (" : ": ") + cap.reason;
    if (line != name)
      line += ")";
    missing.push_back(std::move(line));
  };
  want(req.window, "window", caps.window);
  want(req.gpu, "gpu", caps.gpu);
  want(req.offscreen_render, "offscreen render target",
       caps.offscreen_render);
  want(req.audio, "audio", caps.audio);
  want(req.real_text_metrics, "real text metrics", caps.real_text_metrics);
  want(req.synthetic_input, "synthetic input", caps.synthetic_input);
  if (missing.empty())
    return std::nullopt;
  std::string message = caps.backend + " can't provide ";
  for (std::size_t i = 0; i < missing.size(); ++i)
    message += (i ? "; " : "") + missing[i];
  return InitFailure{InitFailure::Kind::RequirementsUnmet, std::move(message),
                     std::move(missing), caps};
}

namespace capability_detail {

// Probes the plugins own. Function pointers through std::function rather
// than includes, the same way the log sink works: the graphics headers
// shouldn't know what a sound system is, and a build that never includes
// one shouldn't pay for it.
inline std::function<Capability()> &audio_device_probe() {
  static std::function<Capability()> probe;
  return probe;
}
inline std::function<bool()> &audio_switch_probe() {
  static std::function<bool()> probe;
  return probe;
}
inline std::function<Capability()> &synthetic_input_probe() {
  static std::function<Capability()> probe;
  return probe;
}

} // namespace capability_detail

} // namespace afterhours::graphics
