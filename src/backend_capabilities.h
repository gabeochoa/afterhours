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

// Unknown counts as missing in a requirement.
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

struct BackendCapabilities {
  std::string backend = "unregistered";
  bool initialized = false;
  std::optional<DisplayMode> display;
  Capability window;
  Capability gpu;
  Capability offscreen_render;
  Capability audio;
  // Default font only.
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
    BackendFailed,
  };
  Kind kind = Kind::BackendFailed;
  std::string message;
  std::vector<std::string> missing;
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

// Nullopt when everything required is present.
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
    std::string detail =
        cap.status == CapabilityStatus::Unknown ? "unknown" : "";
    if (!cap.reason.empty())
      detail += (detail.empty() ? "" : ": ") + cap.reason;
    missing.push_back(detail.empty() ? name
                                     : std::string(name) + " (" + detail + ")");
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

}

}
