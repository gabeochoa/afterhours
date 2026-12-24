// The none backend's registration. It never had one, so graphics::init
// returned false for every config and a logic-only test couldn't tell
// "there's no GPU here, as intended" from "something broke". Now headless
// init succeeds -- recording draws is a real session -- and a window is a
// named refusal instead of a false with no opinion behind it.
#pragma once

#include "../../graphics_common.h"
#include "font_helper.h"

namespace afterhours::graphics {
namespace none_backend {

inline std::optional<Config> &session() {
  static std::optional<Config> config;
  return config;
}

inline std::optional<InitFailure> none_try_init(const Config &cfg) {
  if (cfg.display == DisplayMode::Windowed)
    return InitFailure{InitFailure::Kind::UnsupportedMode,
                       "the none backend records draw calls and has no "
                       "window to open; ask for headless, or build against "
                       "raylib or sokol",
                       {}, std::nullopt};
  session() = cfg;
  return std::nullopt;
}

inline bool init(const Config &cfg) { return !none_try_init(cfg); }
inline void shutdown() { session().reset(); }
inline bool is_headless() { return session().has_value(); }
inline float get_delta_time() {
  if (!session() || session()->target_fps <= 0)
    return 0.0f;
  return (1.0f / static_cast<float>(session()->target_fps)) *
         session()->time_scale;
}

inline BackendCapabilities report() {
  BackendCapabilities caps;
  caps.backend = "none";
  caps.initialized = session().has_value();
  if (session())
    caps.display = DisplayMode::Headless;
  caps.window = Capability::no("the none backend opens no window");
  caps.gpu = Capability::no("the none backend records draw calls");
  caps.offscreen_render =
      Capability::no("there's no render target to read back");
  caps.audio = Capability::no("this backend has no audio device");
  // Asked every time, because installing the function is exactly the
  // moment this stops being an estimate.
  caps.real_text_metrics =
      measure_text_fn()
          ? Capability::yes("set_measure_text_fn() is installed")
          : Capability::no("text is estimated at 0.5x its height per byte "
                           "until set_measure_text_fn() is installed");
  return caps;
}

inline void ensure_registered() {
  static bool registered = false;
  if (registered)
    return;
  BackendInterface iface{};
  iface.init = init;
  iface.try_init = none_try_init;
  iface.capabilities = report;
  iface.shutdown = shutdown;
  iface.get_delta_time = get_delta_time;
  iface.is_headless = is_headless;
  register_backend(iface);
  registered = true;
}

namespace detail {
struct AutoRegister {
  AutoRegister() { ensure_registered(); }
};
inline AutoRegister auto_register{};
} // namespace detail

} // namespace none_backend
} // namespace afterhours::graphics
