#pragma once

// A nonactivating floating panel: a second surface the library draws
// into, with its own size, backing scale and input queue, that joins
// other apps' spaces and stays up while the reader works elsewhere.
//
// This is the first step of a second window, and docs/second_window.md
// says which step and what the rest costs. The short version: sokol_app
// is a single-window library and the UI plugin keeps one collection and
// one context, so a torn-off tab needs the window globals, the input
// state and the UI root all made per-window. A panel needs none of that
// to be real. It owns an offscreen target the ordinary drawing calls
// render into and presents it in a window of its own, so a Catch Up or
// a Live Agents surface can float beside another app today, and the
// per-window work lands behind an interface that already has a caller.
//
// What it is not: a second UI root. Drawing is the drawing helpers, and
// input is a queue the app reads, because the UI systems lay out one
// tree against one screen size and one pointer. Saying otherwise would
// be a panel that looks finished and eats the main window's clicks.
//
// macOS on sokol today. Elsewhere open() returns nothing and supported()
// says so, rather than a panel that never appears.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../config.h"
#include "../graphics_common.h"
#include "../logging.h"
#include "floating_panel_bridge.h"

namespace afterhours {

#if defined(AFTER_HOURS_SOKOL)
// Defined in the sokol drawing helpers, which a caller drawing into the
// panel includes anyway. Declared rather than included so this header
// stays a window and not the whole backend.
graphics::RenderTextureType load_render_texture(int width, int height);
void unload_render_texture(graphics::RenderTextureType &rt);
void begin_texture_mode(graphics::RenderTextureType &rt);
void end_texture_mode();
namespace graphics::metal_detail {
inline void commit_pending_frame();
}
#endif

#if defined(AFTER_HOURS_SOKOL) && defined(__APPLE__)
#define AFTERHOURS_FLOATING_PANEL_LIVE 1
#endif

namespace floating_panel {

struct Config {
  std::string title = "Panel";
  int width = 360; // logical points, content only
  int height = 480;
  int x = -1; // content's top left on the main screen; -1 places it
  int y = -1;
  bool resizable = true;
  bool closable = true;
  // A nonactivating panel can still be the key window, which is how a
  // palette takes typing without bringing its app forward. Off by
  // default: a status panel that steals the keyboard when it appears is
  // worse than no panel.
  bool takes_keyboard = false;
  bool always_on_top = true;
  // Join every space, including another app's full screen. The reason
  // this exists rather than a popover drawn in the window.
  bool joins_all_spaces = true;
};

enum struct EventKind {
  MouseMoved,
  MouseDown,
  MouseUp,
  MouseDragged,
  Scroll,
  KeyDown,
  KeyUp,
  Resized,
  Closed,
  FocusGained,
  FocusLost,
};

struct Event {
  EventKind kind = EventKind::MouseMoved;
  float x = 0.f; // logical points, y down from the content's top
  float y = 0.f;
  float dx = 0.f; // scroll, in points
  float dy = 0.f;
  int button = 0; // 0 left, 1 right, 2 middle
  int key_code = 0;
  std::uint32_t modifiers = 0; // AH_PANEL_SHIFT and friends
  int width = 0;               // Resized
  int height = 0;
  std::string text; // what a key typed, UTF-8, empty for a chord
};

inline bool supported() {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
  return true;
#else
  return false;
#endif
}

// The bridge enum is this one, offset. Pinned so adding a kind to one
// side alone is a compile error rather than a scroll that closes a panel.
static_assert(static_cast<int>(EventKind::FocusLost) ==
              AH_PANEL_FOCUS_LOST - AH_PANEL_MOUSE_MOVED);

class FloatingPanel {
public:
  FloatingPanel(const FloatingPanel &) = delete;
  FloatingPanel &operator=(const FloatingPanel &) = delete;
  FloatingPanel(FloatingPanel &&other) noexcept
      : panel_(std::exchange(other.panel_, nullptr)),
        target_(other.target_), drawing_(other.drawing_) {
    other.target_ = {};
  }
  FloatingPanel &operator=(FloatingPanel &&other) noexcept {
    if (this != &other) {
      close();
      panel_ = std::exchange(other.panel_, nullptr);
      target_ = other.target_;
      other.target_ = {};
      drawing_ = other.drawing_;
    }
    return *this;
  }
  ~FloatingPanel() { close(); }

  // Nothing where there is no implementation, and nothing where there is
  // no window server: a headless capture run that asks for a panel
  // should find out here, not at the first present.
  static std::optional<FloatingPanel> open(const Config &config) {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (config.width <= 0 || config.height <= 0) {
      log_error("floating panel: a {}x{} panel is not a panel", config.width,
                config.height);
      return std::nullopt;
    }
    std::uint32_t flags = 0;
    if (config.resizable)
      flags |= AH_PANEL_RESIZABLE;
    if (config.closable)
      flags |= AH_PANEL_CLOSABLE;
    if (config.takes_keyboard)
      flags |= AH_PANEL_TAKES_KEYBOARD;
    if (config.always_on_top)
      flags |= AH_PANEL_ALWAYS_ON_TOP;
    if (config.joins_all_spaces)
      flags |= AH_PANEL_JOINS_ALL_SPACES;
    const AhPanelConfig bridge{config.title.c_str(), config.width,
                               config.height,        config.x,
                               config.y,             flags};
    void *panel = ah_panel_open(&bridge);
    if (!panel)
      return std::nullopt;
    return FloatingPanel(panel);
#else
    (void)config;
    return std::nullopt;
#endif
  }

  bool is_open() const { return panel_ && geometry().open; }
  bool visible() const { return panel_ && geometry().visible; }
  bool is_key() const { return panel_ && geometry().key; }
  int width() const { return panel_ ? geometry().width : 0; }
  int height() const { return panel_ ? geometry().height : 0; }
  float backing_scale() const {
    return panel_ ? geometry().backing_scale : 1.f;
  }

  void show() {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (panel_)
      ah_panel_set_visible(panel_, true);
#endif
  }
  void hide() {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (panel_)
      ah_panel_set_visible(panel_, false);
#endif
  }
  void set_title(const std::string &title) {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (panel_)
      ah_panel_set_title(panel_, title.c_str());
#else
    (void)title;
#endif
  }
  void resize(int w, int h) {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (panel_ && w > 0 && h > 0)
      ah_panel_resize(panel_, w, h);
#else
    (void)w;
    (void)h;
#endif
  }
  void *native_window() const {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    return panel_ ? ah_panel_native_window(panel_) : nullptr;
#else
    return nullptr;
#endif
  }

  // Everything the panel was handed since the last call, oldest first.
  // A queue rather than callbacks: the app reads it where it reads the
  // main window's input, and a press between frames is not lost.
  std::vector<Event> poll_events() {
    std::vector<Event> out;
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (!panel_)
      return out;
    AhPanelEvent raw[64];
    while (const int n = ah_panel_poll(panel_, raw, 64)) {
      for (int i = 0; i < n; i++) {
        const AhPanelEvent &e = raw[i];
        Event event;
        event.kind = static_cast<EventKind>(e.kind - AH_PANEL_MOUSE_MOVED);
        event.x = e.x;
        event.y = e.y;
        event.dx = e.dx;
        event.dy = e.dy;
        event.button = e.button;
        event.key_code = e.key_code;
        event.modifiers = e.modifiers;
        event.width = e.width;
        event.height = e.height;
        event.text = e.text;
        out.push_back(std::move(event));
      }
      if (n < 64)
        break;
    }
#endif
    return out;
  }

  // Starts a frame in the panel's own target, at its backing scale, and
  // says the logical size to draw in. Draw it outside the main window's
  // pass -- before begin_drawing or after end_drawing -- because a
  // texture pass ends the pass it finds and nothing puts the swapchain
  // back. That is a sokol pass rule, not a panel one, and it is the same
  // rule an offscreen capture already lives by.
  std::optional<std::pair<int, int>> begin() {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (!panel_ || drawing_)
      return std::nullopt;
    const AhPanelGeometry g = geometry();
    if (!g.open || g.width <= 0 || g.height <= 0)
      return std::nullopt;
    const int scale = std::max(1, static_cast<int>(g.backing_scale + 0.5f));
    if (target_.color_img_id == 0 || target_.width != g.width * scale ||
        target_.height != g.height * scale || target_.scale != scale) {
      if (target_.color_img_id)
        unload_render_texture(target_);
      target_ = load_render_texture(g.width * scale, g.height * scale);
      target_.scale = scale;
      if (target_.color_img_id == 0) {
        log_error("floating panel: no render target at {}x{}",
                  g.width * scale, g.height * scale);
        return std::nullopt;
      }
    }
    begin_texture_mode(target_);
    drawing_ = true;
    return std::pair{g.width, g.height};
#else
    return std::nullopt;
#endif
  }

  // Ends the frame and puts it on the panel. False when the drawable
  // could not be had, which happens while a panel is off screen; the
  // next frame tries again and nothing is queued in between.
  bool end_and_present() {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (!panel_ || !drawing_)
      return false;
    end_texture_mode();
    drawing_ = false;
    graphics::metal_detail::commit_pending_frame();
    const std::uint32_t image =
        target_.resolve_img_id ? target_.resolve_img_id : target_.color_img_id;
    return ah_panel_present(panel_, image, target_.width, target_.height);
#else
    return false;
#endif
  }

  // The target the last frame went into, for a capture or a readback.
  const graphics::RenderTextureType &target() const { return target_; }

  void close() {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (drawing_) {
      end_texture_mode();
      drawing_ = false;
    }
    if (target_.color_img_id)
      unload_render_texture(target_);
    target_ = {};
#endif
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    if (panel_)
      ah_panel_close(panel_);
#endif
    panel_ = nullptr;
  }

private:
  explicit FloatingPanel(void *panel) : panel_(panel) {}
  AhPanelGeometry geometry() const {
#ifdef AFTERHOURS_FLOATING_PANEL_LIVE
    return ah_panel_geometry(panel_);
#else
    return {};
#endif
  }

  void *panel_ = nullptr;
  graphics::RenderTextureType target_{};
  bool drawing_ = false;
};

} // namespace floating_panel
} // namespace afterhours
