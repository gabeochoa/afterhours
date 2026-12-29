
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <sstream>
#include <vector>

#include "../core/base_component.h"
#include "../core/entity_query.h"
#include "../core/system.h"
#include "../developer.h"
// Only the backend branches below use graphics:: (metal_detail / is_headless /
// set_window_size). graphics.h #errors without a backend, so guard the include
// to keep backend-agnostic consumers (e.g. the layout tests) building.
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../graphics.h"
#endif
#include "../logging.h"
#include "../warn_once.h"
#include "../window_helpers.h"

// Forward declarations: sapp_* from sokol_app.h, and the Cocoa resize
// helper defined in the app's .mm translation unit (Metal only).
#ifdef AFTER_HOURS_SOKOL
extern "C" int sapp_width(void);
extern "C" int sapp_height(void);
extern "C" float sapp_dpi_scale(void);
#endif
#ifdef AFTER_HOURS_USE_METAL
extern "C" void metal_set_window_size(int width, int height);
#endif

namespace afterhours {

struct window_manager : developer::Plugin {
  struct Resolution {
    int width = 0;
    int height = 0;

    friend std::ostream &operator<<(std::ostream &os, const Resolution &rez) {
      os << "(" << rez.width << "," << rez.height << ")";
      return os;
    }

    bool operator==(const Resolution &other) const {
      return width == other.width && height == other.height;
    }

    bool operator<(const Resolution &r) const {
      return width * height < r.width * r.height;
    }

    operator std::string() const {
      std::ostringstream oss;
      oss << "(" << width << "," << height << ")";
      return oss.str();
    }
  };

  // What fetch_current_resolution() reports when the backend has no window to
  // measure -- a headless run, or a call before the window exists. Without it
  // the render size is 0, every layout collapses, and nothing says why.
  // Assign before the first frame to pick a different size.
  inline static Resolution headless_resolution{1280, 720};

#ifdef AFTER_HOURS_USE_RAYLIB
  static Resolution fetch_current_resolution() {
    const auto scale = raylib::GetWindowScaleDPI();
    const float rw =
        static_cast<float>(raylib::GetRenderWidth()) / std::max(1.0f, scale.x);
    const float rh =
        static_cast<float>(raylib::GetRenderHeight()) / std::max(1.0f, scale.y);

    if (rw <= 0.f || rh <= 0.f) {
      warn_once(0, "window reported a {}x{} render size, so layout has "
                   "nothing to work with; using {}. Normal headless -- set "
                   "window_manager::headless_resolution to change it.",
                rw, rh, std::string(headless_resolution));
      return headless_resolution;
    }

    const float target_aspect = 16.0f / 9.0f;
    int width = 0;
    int height = 0;
    if (rw / rh >= target_aspect) {
      height = static_cast<int>(std::round(rh));
      width = static_cast<int>(std::round(rh * target_aspect));
    } else {
      width = static_cast<int>(std::round(rw));
      height = static_cast<int>(std::round(rw / target_aspect));
    }

    return Resolution{.width = width, .height = height};
  }

  // Set by set_window_size below. On Windows raylib echoes the LOGICAL
  // creation size until the first set (or OS-driven change), then reports
  // PHYSICAL pixels; fetch_raw_window_size uses this to divide only real
  // physical values.
  inline static bool window_size_requested = false;

  static Resolution fetch_raw_window_size() {
    // Raw client size in LOGICAL (setting) units -- unlike
    // fetch_current_resolution this is not fitted to 16:9, so edge drags to
    // odd sizes round-trip instead of snapping back.
    window_size_requested =
        window_size_requested ||
        graphics::raylib_backend::raylib_window_size_applied();
    const int raw_w = raylib::GetScreenWidth();
    const int raw_h = raylib::GetScreenHeight();
    if (raw_w <= 0 || raw_h <= 0) return headless_resolution;
#if !defined(_WIN32)
    // Outside Windows raylib reports logical units already (points on
    // macOS), before and after a set, so there is nothing to convert.
    (void)window_size_requested;
    return Resolution{.width = raw_w, .height = raw_h};
#else
    const auto scale = raylib::GetWindowScaleDPI();
    const float sx = std::max(1.0f, scale.x);
    const float sy = std::max(1.0f, scale.y);
    if (!window_size_requested && (raw_w != raylib::GetRenderWidth() ||
                                   raw_h != raylib::GetRenderHeight())) {
      // Creation echo (logical); the framebuffer is always physical, so a
      // mismatch before any set means this value was never scaled.
      return Resolution{.width = raw_w, .height = raw_h};
    }
    return Resolution{
        .width = static_cast<int>(std::round(raw_w / sx)),
        .height = static_cast<int>(std::round(raw_h / sy)),
    };
#endif
  }

  static Resolution fetch_maximum_resolution() {
    const int monitor = raylib::GetCurrentMonitor();
    int width = raylib::GetMonitorWidth(monitor);
    int height = raylib::GetMonitorHeight(monitor);
    if (width <= 0 || height <= 0) {
      width = raylib::GetScreenWidth();
      height = raylib::GetScreenHeight();
    }
    if (width <= 0 || height <= 0) {
      width = 1920;
      height = 1080;
    }
    return Resolution{width, height};
  }

  static void set_window_size(const int width, const int height) {
    // Logical units, queued by the backend and applied between passes, with
    // the Windows DPI conversion beside the window. One path: this used to
    // be a second implementation that crashed a settings screen mid-render.
    graphics::set_window_size(width, height);
  }
#elif defined(AFTER_HOURS_SOKOL)
  // Sokol backend — uses sapp_width()/sapp_height() for current
  // resolution. Windowed resizing is Cocoa-only (see set_window_size).
  static Resolution fetch_current_resolution() {
    // Return logical (CSS) pixel dimensions so the UI works consistently
    // regardless of DPI scale. The metal_detail accessors return the headless
    // offscreen size (dpi=1) when there is no window.
    const float dpi = std::max(0.01f, graphics::metal_detail::dpi_scale());
    const int w = graphics::metal_detail::screen_w();
    const int h = graphics::metal_detail::screen_h();
    if (w <= 0 || h <= 0) {
      warn_once(0, "sokol reported a {}x{} size, so layout has nothing to "
                   "work with; using {}. Set "
                   "window_manager::headless_resolution to change it.",
                w, h, std::string(headless_resolution));
      return headless_resolution;
    }
    // Rounded, like fetch_raw_window_size below. Truncating here made the
    // two disagree by a pixel at fractional scales, so a layout sized from
    // one and a window restored from the other didn't match.
    return Resolution{
        .width = static_cast<int>(std::round(static_cast<float>(w) / dpi)),
        .height = static_cast<int>(std::round(static_cast<float>(h) / dpi)),
    };
  }

  static Resolution fetch_raw_window_size() {
    // Raw window size in logical units (no 16:9 fit); see above.
    const float dpi = std::max(0.01f, graphics::metal_detail::dpi_scale());
    const int w = graphics::metal_detail::screen_w();
    const int h = graphics::metal_detail::screen_h();
    if (w <= 0 || h <= 0) return headless_resolution;
    return Resolution{
        .width = static_cast<int>(std::round(w / dpi)),
        .height = static_cast<int>(std::round(h / dpi)),
    };
  }

  static Resolution fetch_maximum_resolution() {
    // Conservative fallback; a proper implementation would query
    // NSScreen.mainScreen.frame, but this is sufficient for now.
    return Resolution{.width = 3840, .height = 2160};
  }

  // Windowed resize is Cocoa-only (sokol_impl.mm) on Metal. Headless
  // resizes the offscreen render target (MetalPlatformAPI::set_window_size).
  static void set_window_size(const int width, const int height) {
    graphics::set_window_size(width, height);
  }
#else
  static Resolution fetch_maximum_resolution() {
    return Resolution{.width = 1280, .height = 720};
  }
  static Resolution fetch_current_resolution() { return headless_resolution; }
  static Resolution fetch_raw_window_size() { return headless_resolution; }
  static void set_window_size(const int width, const int height) {
    if (width > 0 && height > 0)
      headless_resolution = Resolution{width, height};
    warn_once(0, "@notimplemented window_manager::set_window_size on this "
                 "backend");
  }
#endif

  static std::vector<Resolution> fetch_available_resolutions() {
    // These come from the steam hardware survey: jan 5 2025
    static const Resolution kCandidates[] = {
        {1280, 720},  {1280, 800},  {1280, 1024}, {1360, 768},  {1366, 768},
        {1440, 900},  {1600, 900},  {1680, 1050}, {1920, 1080}, {1920, 1200},
        {2560, 1080}, {2560, 1440}, {2560, 1600}, {2880, 1800}, {3440, 1440},
        {3840, 2160}, {5120, 1440},
    };

    const Resolution max = fetch_maximum_resolution();
    std::vector<Resolution> resolutions;
    resolutions.reserve(sizeof(kCandidates) / sizeof(kCandidates[0]));
    for (const Resolution &res : kCandidates) {
      if (res.width <= max.width && res.height <= max.height)
        resolutions.push_back(res);
    }
    if (resolutions.empty())
      resolutions.push_back(Resolution{1280, 720});

    return resolutions;
  }

  // Where content lands inside the window, and the scale between them.
  //
  // A fixed content resolution presented into a differently-shaped window is
  // letterboxed. That transform used to be derived inline inside
  // get_mouse_position and exposed nowhere, so an app presenting its own
  // render texture had to re-derive it and keep the two in step by comment.
  // It also has an inverse now, which an OS cursor rect, an IME candidate
  // window or a drag hit region all need.
  // Units, once, because every conversion below depends on them and none of
  // the names used to say. Window space is LOGICAL window pixels: macOS
  // points, CSS pixels, what a scaled Windows display calls 1280 when the
  // framebuffer holds 1920. Content space is the game's own resolution,
  // which is what layout, measurement, hit tests and injected pointers all
  // speak. Device pixels appear only in render-target and framebuffer
  // sizes. docs/units.md has the whole table.
  struct Viewport {
    RectangleType dest{}; // content's rect, in logical window pixels
    float scale = 1.f;    // content pixels per logical window pixel
  };

  // The maths itself, over values. The singleton-reading overload below is
  // a caller of this and so is State, because a letterbox that the plugin
  // and a callback app compute separately is a hit test waiting to drift
  // away from the pixels.
  static Viewport content_viewport(Resolution content, int window_w,
                                   int window_h) {
    Viewport vp;
    vp.dest = RectangleType{0.f, 0.f, static_cast<float>(window_w),
                            static_cast<float>(window_h)};
    if (window_w <= 0 || window_h <= 0 || content.width <= 0 ||
        content.height <= 0)
      return vp;
    const auto [dest_w, dest_h] = graphics::letterbox_content_size(
        content.width, content.height, window_w, window_h);
    const auto [dest_x, dest_y] = graphics::window_centre_position(
        0, 0, window_w, window_h, dest_w, dest_h);
    vp.dest = RectangleType{static_cast<float>(dest_x),
                            static_cast<float>(dest_y),
                            static_cast<float>(dest_w),
                            static_cast<float>(dest_h)};
    vp.scale = dest_w > 0 ? static_cast<float>(content.width) /
                                static_cast<float>(dest_w)
                          : 1.f;
    return vp;
  }

  // Identity when there is no resolution to letterbox against, so a caller
  // that does not use one is unaffected.
  static Viewport content_viewport(int window_w, int window_h) {
    const auto *pcr =
        EntityHelper::get_singleton_cmp<ProvidesCurrentResolution>();
    if (pcr == nullptr)
      return content_viewport(Resolution{}, window_w, window_h);
    return content_viewport(pcr->should_refetch ? fetch_current_resolution()
                                                : pcr->current_resolution,
                            window_w, window_h);
  }

  // A point on a letterbox bar maps linearly too, so it lands outside the
  // content rect where hit tests correctly miss it.
  static Vector2Type window_to_content(Vector2Type p, const Viewport &vp) {
    return Vector2Type{(p.x - vp.dest.x) * vp.scale,
                       (p.y - vp.dest.y) * vp.scale};
  }

  // The same conversion for a movement rather than a position: scale only,
  // never the letterbox offset. Mouse deltas skipped this entirely, so a
  // drag travelled at the wrong speed whenever the window wasn't exactly
  // the content size, while the position beside it was right.
  static Vector2Type window_delta_to_content(Vector2Type d, int window_w,
                                             int window_h) {
    const float scale = content_viewport(window_w, window_h).scale;
    return Vector2Type{d.x * scale, d.y * scale};
  }
  static Vector2Type content_delta_to_window(Vector2Type d, int window_w,
                                             int window_h) {
    const float scale = content_viewport(window_w, window_h).scale;
    if (scale <= 0.f)
      return d;
    return Vector2Type{d.x / scale, d.y / scale};
  }

  static Vector2Type content_to_window(Vector2Type p, const Viewport &vp) {
    if (vp.scale <= 0.f)
      return p;
    return Vector2Type{vp.dest.x + p.x / vp.scale,
                       vp.dest.y + p.y / vp.scale};
  }

  static Vector2Type window_to_content(Vector2Type p, int window_w,
                                       int window_h) {
    return window_to_content(p, content_viewport(window_w, window_h));
  }

  static Vector2Type content_to_window(Vector2Type p, int window_w,
                                       int window_h) {
    return content_to_window(p, content_viewport(window_w, window_h));
  }

  // Resolution state a callback app can own (plant G3). The plugin keeps
  // this in ProvidesCurrentResolution and refetches it from a system, which
  // is no use to an app with neither, so plant couldn't letterbox or map a
  // mouse at all. Here the logical size is yours, you say how big the
  // window got, and everything else is the same arithmetic the plugin and
  // present.h already use:
  //
  //   window_manager::State view{{1280, 720}};
  //   view.set_window(graphics::get_screen_width(), ...);
  //   present_render_texture(view.dest());
  //   auto mouse = view.window_to_content(raw_mouse);
  //
  // A logical size of 0 means "whatever the window is", which gives the
  // identity mapping rather than a divide by zero.
  struct State {
    Resolution logical{};
    int window_w = 0;
    int window_h = 0;

    State() = default;
    explicit State(Resolution logical_size) : logical(logical_size) {}
    State(Resolution logical_size, int w, int h)
        : logical(logical_size), window_w(w), window_h(h) {}

    void set_window(int w, int h) {
      window_w = w;
      window_h = h;
    }
    // Ask the backend, the way CollectCurrentResolution would have. The raw
    // size, not the 16:9-fitted one: fitting is this struct's job, and
    // fitting twice would lose the bars.
    void refresh_window() {
      const Resolution raw = fetch_raw_window_size();
      set_window(raw.width, raw.height);
    }
    void set_logical(Resolution size) { logical = size; }

    [[nodiscard]] Viewport viewport() const {
      return content_viewport(logical, window_w, window_h);
    }
    [[nodiscard]] RectangleType dest() const { return viewport().dest; }
    // Content pixels per window pixel, matching Viewport::scale. Above 1
    // means the logical scene is being shrunk into a smaller window.
    [[nodiscard]] float scale() const { return viewport().scale; }
    [[nodiscard]] float window_scale() const {
      const float s = scale();
      return s > 0.f ? 1.f / s : 1.f;
    }
    [[nodiscard]] bool letterboxed() const {
      const RectangleType d = dest();
      return d.x > 0.f || d.y > 0.f || d.width < window_w ||
             d.height < window_h;
    }
    [[nodiscard]] bool contains(Vector2Type window_point) const {
      const RectangleType d = dest();
      return window_point.x >= d.x && window_point.y >= d.y &&
             window_point.x < d.x + d.width &&
             window_point.y < d.y + d.height;
    }

    [[nodiscard]] Vector2Type window_to_content(Vector2Type p) const {
      return window_manager::window_to_content(p, viewport());
    }
    // The same mapping for a caller that needs to know the cursor is over a
    // bar, instead of being handed the raw point back and treating it as
    // content. A click on a bar shouldn't land in the world.
    [[nodiscard]] std::optional<Vector2Type>
    try_window_to_content(Vector2Type p) const {
      if (!contains(p)) return std::nullopt;
      return window_to_content(p);
    }
    [[nodiscard]] Vector2Type content_to_window(Vector2Type p) const {
      return window_manager::content_to_window(p, viewport());
    }
    [[nodiscard]] RectangleType content_rect_to_window(RectangleType r) const {
      const Vector2Type o = content_to_window(Vector2Type{r.x, r.y});
      const float s = window_scale();
      return {o.x, o.y, r.width * s, r.height * s};
    }
    [[nodiscard]] RectangleType window_rect_to_content(RectangleType r) const {
      const Viewport vp = viewport();
      return {(r.x - vp.dest.x) * vp.scale, (r.y - vp.dest.y) * vp.scale,
              r.width * vp.scale, r.height * vp.scale};
    }
  };

  struct PresentedFrame {
    int window_w = 0;
    int window_h = 0;
    Viewport viewport{};
  };

  static PresentedFrame presented_frame(int window_w, int window_h) {
    return PresentedFrame{window_w, window_h,
                          content_viewport(window_w, window_h)};
  }

  static Vector2Type present_logical(Vector2Type p, int window_w,
                                     int window_h) {
    return content_to_window(p, window_w, window_h);
  }

  static Vector2Type layout_to_window(Vector2Type p, int window_w,
                                      int window_h, float ui_scale = 1.f,
                                      Vector2Type scroll_offset = {0.f, 0.f}) {
    const float s = ui_scale > 0.f ? ui_scale : 1.f; // never divide by zero
    return content_to_window(
        Vector2Type{p.x * s - scroll_offset.x, p.y * s - scroll_offset.y},
        window_w, window_h);
  }

  static Vector2Type window_to_layout(Vector2Type p, int window_w,
                                      int window_h, float ui_scale = 1.f,
                                      Vector2Type scroll_offset = {0.f, 0.f}) {
    const float s = ui_scale > 0.f ? ui_scale : 1.f;
    const Vector2Type c = window_to_content(p, window_w, window_h);
    return Vector2Type{(c.x + scroll_offset.x) / s,
                       (c.y + scroll_offset.y) / s};
  }

  static RectangleType layout_rect_to_window(RectangleType r, int window_w,
                                             int window_h,
                                             float ui_scale = 1.f,
                                             Vector2Type scroll_offset = {
                                                 0.f, 0.f}) {
    const float s = ui_scale > 0.f ? ui_scale : 1.f;
    const Viewport vp = content_viewport(window_w, window_h);
    const float inv = vp.scale > 0.f ? 1.f / vp.scale : 1.f;
    const Vector2Type o = layout_to_window(Vector2Type{r.x, r.y}, window_w,
                                           window_h, s, scroll_offset);
    return RectangleType{o.x, o.y, r.width * s * inv, r.height * s * inv};
  }

  static RectangleType window_to_layout_rect(RectangleType r, int window_w,
                                             int window_h,
                                             float ui_scale = 1.f,
                                             Vector2Type scroll_offset = {
                                                 0.f, 0.f}) {
    const float s = ui_scale > 0.f ? ui_scale : 1.f;
    const Viewport vp = content_viewport(window_w, window_h);
    const Vector2Type o = window_to_layout(Vector2Type{r.x, r.y}, window_w,
                                           window_h, s, scroll_offset);
    return RectangleType{o.x, o.y, r.width * vp.scale / s,
                         r.height * vp.scale / s};
  }

  struct ProvidesCurrentResolution : public BaseComponent {
    bool should_refetch = true;
    Resolution current_resolution;
    ProvidesCurrentResolution() {}
    ProvidesCurrentResolution(const Resolution &rez) : current_resolution(rez) {
      should_refetch = false;
    }
    [[nodiscard]] int width() const { return current_resolution.width; }
    [[nodiscard]] int height() const { return current_resolution.height; }
  };

  struct CollectCurrentResolution : System<ProvidesCurrentResolution> {
    virtual void for_each_with(Entity &, ProvidesCurrentResolution &pCR,
                               const float) override {
      if (pCR.should_refetch) {
        pCR.current_resolution = fetch_current_resolution();
      }
    }
  };

  struct ProvidesTargetFPS : public BaseComponent {
    int fps;
    ProvidesTargetFPS(const int f) : fps(f) {}
  };

  struct ProvidesAvailableWindowResolutions : BaseComponent {
    bool should_refetch = true;
    std::vector<Resolution> available_resolutions;
    ProvidesAvailableWindowResolutions() {}
    ProvidesAvailableWindowResolutions(const std::vector<Resolution> &rez)
        : available_resolutions(rez) {
      should_refetch = false;
    }

    [[nodiscard]] const std::vector<Resolution> &fetch_data() const {
      return available_resolutions;
    }

    [[nodiscard]] size_t current_index() const {
      if (available_resolutions.empty())
        return 0;
      const auto &entity = EntityQuery({.force_merge = true})
                               .whereHasComponent<ProvidesCurrentResolution>()
                               .gen_first_enforce();
      const ProvidesCurrentResolution &pcr =
          entity.get<ProvidesCurrentResolution>();

      for (size_t i = 0; i < available_resolutions.size(); i++) {
        if (pcr.current_resolution == available_resolutions[i]) {
          return i;
        }
      }

      // If current resolution is not in the list, find the closest match
      size_t closest_index = 0;
      int min_diff = std::numeric_limits<int>::max();

      for (size_t i = 0; i < available_resolutions.size(); i++) {
        const int diff = std::abs(pcr.current_resolution.width -
                                  available_resolutions[i].width) +
                         std::abs(pcr.current_resolution.height -
                                  available_resolutions[i].height);
        if (diff < min_diff) {
          min_diff = diff;
          closest_index = i;
        }
      }

      log_once_per(
          std::chrono::minutes(1), VENDOR_LOG_WARN,
          "Could not find the current resolution {} as an available "
          "resolution, using closest match {}",
          static_cast<std::string>(pcr.current_resolution).c_str(),
          static_cast<std::string>(available_resolutions[closest_index])
              .c_str());

      return closest_index;
    }

    Resolution on_data_changed(size_t index) {
      ProvidesCurrentResolution &pcr =
          *(EntityHelper::get_singleton_cmp<ProvidesCurrentResolution>());
      if (available_resolutions.empty()) {
        log_warn("resolution: no available resolutions; keeping current {}",
                 static_cast<std::string>(pcr.current_resolution));
        return pcr.current_resolution;
      }
      // A saved index can come from a bigger monitor than this one.
      if (index >= available_resolutions.size()) {
        log_info("resolution: index {} out of range for {} available "
                 "resolutions; falling back to the current resolution",
                 index, available_resolutions.size());
        index = current_index();
      }
      pcr.current_resolution = available_resolutions[index];
      set_window_size(pcr.current_resolution.width,
                      pcr.current_resolution.height);
      return pcr.current_resolution;
    }
  };

  struct CollectAvailableResolutions
      : System<ProvidesAvailableWindowResolutions> {
    virtual void for_each_with(Entity &,
                               ProvidesAvailableWindowResolutions &pAWR,
                               const float) override {
      if (pAWR.should_refetch) {
        pAWR.available_resolutions = fetch_available_resolutions();
        pAWR.should_refetch = false;
      }
    }
  };

  // Default overload for PluginCore concept compatibility (uses 60 FPS default)
  static void add_singleton_components(Entity &entity) {
    add_singleton_components(entity, 60);
  }

  static void add_singleton_components(Entity &entity, const int target_fps) {
    entity.addComponent<ProvidesTargetFPS>(target_fps);
    entity.addComponent<ProvidesCurrentResolution>();
    entity.addComponent<ProvidesAvailableWindowResolutions>();

    EntityHelper::registerSingleton<ProvidesTargetFPS>(entity);
    EntityHelper::registerSingleton<ProvidesCurrentResolution>(entity);
    EntityHelper::registerSingleton<ProvidesAvailableWindowResolutions>(entity);
  }

  static void add_singleton_components(Entity &entity, const Resolution &rez,
                                       const int target_fps) {
    entity.addComponent<ProvidesTargetFPS>(target_fps);
    entity.addComponent<ProvidesCurrentResolution>(rez);
    entity.addComponent<ProvidesAvailableWindowResolutions>();

    EntityHelper::registerSingleton<ProvidesTargetFPS>(entity);
    EntityHelper::registerSingleton<ProvidesCurrentResolution>(entity);
    EntityHelper::registerSingleton<ProvidesAvailableWindowResolutions>(entity);
  }

  static void add_singleton_components(
      Entity &entity, const Resolution &rez, const int target_fps,
      const std::vector<Resolution> &available_resolutions) {
    entity.addComponent<ProvidesTargetFPS>(target_fps);
    entity.addComponent<ProvidesCurrentResolution>(rez);
    entity.addComponent<ProvidesAvailableWindowResolutions>(
        available_resolutions);

    EntityHelper::registerSingleton<ProvidesTargetFPS>(entity);
    EntityHelper::registerSingleton<ProvidesCurrentResolution>(entity);
    EntityHelper::registerSingleton<ProvidesAvailableWindowResolutions>(entity);
  }

  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<
            developer::EnforceSingleton<ProvidesCurrentResolution>>());
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<ProvidesTargetFPS>>());
    sm.register_update_system(
        std::make_unique<
            developer::EnforceSingleton<ProvidesAvailableWindowResolutions>>());
  }

  static void register_update_systems(SystemManager &sm) {
    sm.register_update_system(std::make_unique<CollectCurrentResolution>());
    sm.register_update_system(std::make_unique<CollectAvailableResolutions>());
  }
};

// Compile-time verification that window_manager satisfies the PluginCore
// concept
static_assert(developer::PluginCore<window_manager>,
              "window_manager must implement the core plugin interface");

struct WindowManagerPlugin {
  int target_fps = 60;
  std::optional<window_manager::Resolution> resolution{};
  std::vector<window_manager::Resolution> available_resolutions{};

  void install(PluginContext &ctx) const {
    ctx.ensure_singleton<window_manager::ProvidesTargetFPS>(target_fps);
    if (resolution.has_value()) {
      ctx.ensure_singleton<window_manager::ProvidesCurrentResolution>(
          *resolution);
    } else {
      ctx.ensure_singleton<window_manager::ProvidesCurrentResolution>();
    }
    if (!available_resolutions.empty()) {
      ctx.ensure_singleton<window_manager::ProvidesAvailableWindowResolutions>(
          available_resolutions);
    } else {
      ctx.ensure_singleton<window_manager::ProvidesAvailableWindowResolutions>();
    }
    ctx.add_system(Stage::PreUpdate,
                   std::make_unique<window_manager::CollectCurrentResolution>());
    ctx.add_system(
        Stage::PreUpdate,
        std::make_unique<window_manager::CollectAvailableResolutions>());
  }
};
static_assert(InstallablePlugin<WindowManagerPlugin>);

} // namespace afterhours
