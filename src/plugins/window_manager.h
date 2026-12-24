
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <sstream>
#include <utility>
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

  using SizeUnits = graphics::SizeUnits;
  using WindowUnits = graphics::WindowUnits;

  struct WindowRequest {
    Resolution size{0, 0};
    SizeUnits units = SizeUnits::Logical;
    // Empty uses the minimum last given to set_min_size, if any.
    Resolution minimum{0, 0};
    SizeUnits minimum_units = SizeUnits::Logical;
    // Total logical room left for decorations and a taskbar when fitting.
    int margin_x = 24;
    int margin_y = 48;
    bool fit = true;
    bool centre = true;
  };

  struct Placement {
    Resolution backend_size{0, 0};
    Resolution logical_size{0, 0};
    Resolution pixel_size{0, 0};
    std::pair<int, int> position{};
    graphics::DisplayRect monitor{};
    bool fitted = false;
  };

  static WindowUnits current_window_units() {
    WindowUnits units;
    units.platform = graphics::compiled_window_platform();
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    const auto dpi = graphics::get_window_scale_dpi();
    units.dpi_x = dpi.x;
    units.dpi_y = dpi.y;
    if (units.platform == graphics::WindowPlatform::Windows) {
      // raylib echoes the logical creation size until the first resize, so
      // a measured ratio would mistake device pixels for points. GLFW
      // screen coordinates on Windows are device pixels; say so.
      units.framebuffer_x = units.framebuffer_y = 1.f;
    } else if (graphics::is_window_ready() && !graphics::is_headless() &&
               graphics::get_screen_width() > 0 &&
               graphics::get_screen_height() > 0) {
      units.framebuffer_x = static_cast<float>(graphics::get_render_width()) /
                            graphics::get_screen_width();
      units.framebuffer_y = static_cast<float>(graphics::get_render_height()) /
                            graphics::get_screen_height();
    }
#endif
    return units;
  }

  static Resolution to_backend_size(Resolution size, SizeUnits units,
                                    WindowUnits model = current_window_units()) {
    const auto out = model.to_backend(size.width, size.height, units);
    return {out.first, out.second};
  }
  static Resolution from_backend_size(
      Resolution size, SizeUnits units,
      WindowUnits model = current_window_units()) {
    const auto out = model.from_backend(size.width, size.height, units);
    return {out.first, out.second};
  }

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
    if (width <= 0 || height <= 0) return Resolution{1920, 1080};
    // Logical, like every other Resolution here. Raw raylib monitor size is
    // screen coordinates (points on macOS, device pixels on Windows/X11);
    // returning it as-is offered a 150% Windows display resolutions
    // half again larger than the logical window they would create.
    const WindowUnits units = current_window_units();
    const auto backend = units.monitor_size_to_backend(width, height);
    return from_backend_size({backend.first, backend.second},
                             SizeUnits::Logical, units);
  }

  static void set_backend_window_size(const int width, const int height) {
    window_size_requested = true;
    raylib::SetWindowSize(width, height);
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
    return Resolution{
        .width = static_cast<int>(static_cast<float>(w) / dpi),
        .height = static_cast<int>(static_cast<float>(h) / dpi),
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
  static void set_backend_window_size(const int width, const int height) {
    if (graphics::is_headless()) {
      graphics::set_window_size(width, height);
      return;
    }
#ifdef AFTER_HOURS_USE_METAL
    ::metal_set_window_size(width, height);
#else
    log_error("@notimplemented window_manager::set_window_size on this backend");
#endif
  }
#else
  static Resolution fetch_maximum_resolution() {
    return Resolution{.width = 1280, .height = 720};
  }
  static Resolution fetch_current_resolution() { return headless_resolution; }
  static Resolution fetch_raw_window_size() { return headless_resolution; }
  static void set_backend_window_size(const int width, const int height) {
    if (width > 0 && height > 0)
      headless_resolution = Resolution{width, height};
    warn_once(0, "@notimplemented window_manager::set_window_size on this "
                 "backend");
  }
#endif

  // The historical call is logical: points on macOS, 100% units on Windows.
  // raylib takes physical pixels on a scaled Windows display, so the unit
  // model scales up there and nowhere else.
  static void set_window_size(const int width, const int height,
                              SizeUnits units = SizeUnits::Logical) {
    if (width <= 0 || height <= 0) return;
    const Resolution backend = to_backend_size({width, height}, units);
    set_backend_window_size(backend.width, backend.height);
  }

  // Literal backing-store pixels, unfitted. This is the call a resolution
  // picker labelled 2560x1440 wants; apply_window_size below is the one
  // that also keeps it on the monitor and centres it.
  static void set_window_size_pixels(const int width, const int height) {
    set_window_size(width, height, SizeUnits::Pixels);
  }

  inline static std::optional<std::pair<Resolution, SizeUnits>>
      stored_minimum;
  inline static std::optional<WindowRequest> pending_window_request;

  // Pin the OS drag-resize floor and remember it for fitted requests.
  // False where there is no window API to pin.
  static bool set_min_size(Resolution size,
                           SizeUnits units = SizeUnits::Logical) {
    if (size.width <= 0 || size.height <= 0) return false;
    stored_minimum = std::pair{size, units};
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    const Resolution backend = to_backend_size(size, units);
    graphics::set_window_min_size(backend.width, backend.height);
    return true;
#else
    return false;
#endif
  }
  static bool set_min_size(int width, int height,
                           SizeUnits units = SizeUnits::Logical) {
    return set_min_size(Resolution{width, height}, units);
  }

  static bool window_placement_available() {
#ifdef AFTER_HOURS_USE_RAYLIB
    return graphics::is_window_ready() && !graphics::is_headless();
#else
    // sokol_app has no window position and its "monitor" is the window;
    // pretending to centre against that would be a lie with arithmetic.
    return false;
#endif
  }

  // Current monitor in backend units, position included, so a second
  // display left of the primary keeps its negative origin.
  static std::optional<graphics::DisplayRect> current_monitor_rect() {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (!window_placement_available()) return std::nullopt;
    const int monitor = graphics::get_current_monitor();
    const auto size = current_window_units().monitor_size_to_backend(
        graphics::get_monitor_width(monitor),
        graphics::get_monitor_height(monitor));
    if (size.first <= 0 || size.second <= 0) return std::nullopt;
    const auto at = graphics::get_monitor_position(monitor);
    return graphics::DisplayRect{static_cast<int>(std::round(at.x)),
                                 static_cast<int>(std::round(at.y)),
                                 size.first, size.second};
#else
    return std::nullopt;
#endif
  }

  static std::optional<Placement> plan_window_size(const WindowRequest &request) {
    const auto monitor = current_monitor_rect();
    if (!monitor || request.size.width <= 0 || request.size.height <= 0)
      return std::nullopt;
    return plan_window_size(request, *monitor, current_window_units());
  }

  // Pure arm, for tests and for a game planning against a monitor it picked.
  static Placement plan_window_size(const WindowRequest &request,
                                    graphics::DisplayRect monitor,
                                    WindowUnits units) {
    const Resolution wanted = to_backend_size(request.size, request.units, units);
    Resolution minimum{0, 0};
    if (request.minimum.width > 0 && request.minimum.height > 0)
      minimum = to_backend_size(request.minimum, request.minimum_units, units);
    else if (stored_minimum)
      minimum = to_backend_size(stored_minimum->first, stored_minimum->second,
                                units);
    graphics::WindowPlacement placed;
    if (request.fit) {
      const Resolution margins = to_backend_size(
          {std::max(0, request.margin_x), std::max(0, request.margin_y)},
          SizeUnits::Logical, units);
      placed = graphics::fit_window_to_display(
          wanted.width, wanted.height, monitor, minimum.width,
          minimum.height, margins.width, margins.height);
    } else {
      placed.size = {std::max(wanted.width, minimum.width),
                     std::max(wanted.height, minimum.height)};
      placed.fitted = placed.size != std::pair{wanted.width, wanted.height};
      placed.position = graphics::window_centre_position(
          monitor.x, monitor.y, monitor.width, monitor.height,
          placed.size.first, placed.size.second);
    }
    const Resolution backend{placed.size.first, placed.size.second};
    return Placement{backend,
                     from_backend_size(backend, SizeUnits::Logical, units),
                     from_backend_size(backend, SizeUnits::Pixels, units),
                     placed.position, monitor, placed.fitted};
  }

  static std::optional<Placement> fit_to_monitor(
      Resolution size, SizeUnits units = SizeUnits::Logical,
      Resolution minimum = {0, 0}) {
    return plan_window_size(WindowRequest{.size = size,
                                          .units = units,
                                          .minimum = minimum});
  }

  // Fit (unless the request says not to), apply, and centre. Nothing while
  // fullscreen: the OS owns the size then, and a queued settings change
  // should not fight it.
  static std::optional<Placement> apply_window_size(const WindowRequest &request) {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (graphics::is_window_fullscreen()) return std::nullopt;
    const auto placed = plan_window_size(request);
    if (!placed) return std::nullopt;
    set_backend_window_size(placed->backend_size.width,
                            placed->backend_size.height);
    if (request.centre)
      graphics::set_window_position(placed->position.first,
                                    placed->position.second);
    return placed;
#else
    (void)request;
    return std::nullopt;
#endif
  }
  static std::optional<Placement> apply_window_size(
      int width, int height, SizeUnits units = SizeUnits::Logical) {
    return apply_window_size(
        WindowRequest{.size = {width, height}, .units = units});
  }

  // Centre the live window from its framebuffer, the only truthful size
  // before the first programmatic resize on scaled Windows, where the
  // screen size still echoes the logical creation size.
  static bool center_on_monitor() {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (graphics::is_window_fullscreen()) return false;
    const auto monitor = current_monitor_rect();
    if (!monitor) return false;
    const Resolution backend = to_backend_size(
        {graphics::get_render_width(), graphics::get_render_height()},
        SizeUnits::Pixels);
    if (backend.width <= 0 || backend.height <= 0) return false;
    const auto at = graphics::window_centre_position(
        monitor->x, monitor->y, monitor->width, monitor->height,
        backend.width, backend.height);
    graphics::set_window_position(at.first, at.second);
    return true;
#else
    return false;
#endif
  }
  static bool centre_on_monitor() { return center_on_monitor(); }

  // Actual minus centred, in backend units. Zero is centred; a script can
  // say how far off it was instead of only that it failed.
  static std::optional<std::pair<int, int>> window_center_error() {
#ifdef AFTER_HOURS_USE_RAYLIB
    const auto monitor = current_monitor_rect();
    if (!monitor) return std::nullopt;
    const Resolution backend = to_backend_size(
        {graphics::get_render_width(), graphics::get_render_height()},
        SizeUnits::Pixels);
    const auto want = graphics::window_centre_position(
        monitor->x, monitor->y, monitor->width, monitor->height,
        backend.width, backend.height);
    const auto at = graphics::get_window_position();
    return std::pair{static_cast<int>(std::round(at.x)) - want.first,
                     static_cast<int>(std::round(at.y)) - want.second};
#else
    return std::nullopt;
#endif
  }

  // A settings click happens mid-frame, inside layout that is using the old
  // size. Queue the latest request and apply it at frame start; E2EApp does
  // that in its tick, a game loop calls apply_pending_window_resize itself.
  static void request_size(WindowRequest request) {
    pending_window_request = request;
  }
  static void request_size(int width, int height,
                           SizeUnits units = SizeUnits::Logical) {
    request_size(WindowRequest{.size = {width, height}, .units = units});
  }
  static std::optional<Placement> apply_pending_window_resize() {
    if (!pending_window_request) return std::nullopt;
    const WindowRequest request = *pending_window_request;
    pending_window_request.reset();
    return apply_window_size(request);
  }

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
  struct Viewport {
    RectangleType dest{}; // content's rect in window space
    float scale = 1.f;    // content pixels per window pixel
  };

  // Identity when there is no resolution to letterbox against, so a caller
  // that does not use one is unaffected.
  static Viewport content_viewport(int window_w, int window_h) {
    Viewport vp;
    vp.dest = RectangleType{0.f, 0.f, static_cast<float>(window_w),
                            static_cast<float>(window_h)};
    const auto *pcr =
        EntityHelper::get_singleton_cmp<ProvidesCurrentResolution>();
    if (pcr == nullptr || window_w <= 0 || window_h <= 0)
      return vp;

    const Resolution effective = pcr->should_refetch
                                     ? fetch_current_resolution()
                                     : pcr->current_resolution;
    const float content_w = static_cast<float>(effective.width);
    const float content_h = static_cast<float>(effective.height);
    if (content_w <= 0.f || content_h <= 0.f)
      return vp;

    const auto [dest_w, dest_h] = graphics::letterbox_content_size(
        static_cast<int>(content_w), static_cast<int>(content_h), window_w,
        window_h);
    const auto [dest_x, dest_y] = graphics::window_centre_position(
        0, 0, window_w, window_h, dest_w, dest_h);
    vp.dest = RectangleType{static_cast<float>(dest_x),
                            static_cast<float>(dest_y),
                            static_cast<float>(dest_w),
                            static_cast<float>(dest_h)};
    vp.scale = dest_w > 0 ? content_w / static_cast<float>(dest_w) : 1.f;
    return vp;
  }

  // Outside the letterbox returns the point unchanged, matching what
  // get_mouse_position did with a cursor over a bar.
  static Vector2Type window_to_content(Vector2Type p, int window_w,
                                       int window_h) {
    const Viewport vp = content_viewport(window_w, window_h);
    if (p.x < vp.dest.x || p.x > vp.dest.x + vp.dest.width ||
        p.y < vp.dest.y || p.y > vp.dest.y + vp.dest.height)
      return p;
    return Vector2Type{(p.x - vp.dest.x) * vp.scale,
                       (p.y - vp.dest.y) * vp.scale};
  }

  static Vector2Type content_to_window(Vector2Type p, int window_w,
                                       int window_h) {
    const Viewport vp = content_viewport(window_w, window_h);
    if (vp.scale <= 0.f)
      return p;
    return Vector2Type{vp.dest.x + p.x / vp.scale,
                       vp.dest.y + p.y / vp.scale};
  }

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
