// floating_panel_test.cpp
// A real nonactivating panel on a real window server: its own target at
// its own backing scale, its own input queue, and the main surface
// unharmed by drawing it. Sokol itself is headless here, which is the
// interesting half -- there is no sokol_app window at all, and the panel
// still appears, because it never was sokol_app's.
//
// With --png <path> it photographs the panel window itself,
// chrome and all, and falls back to the target
// it presented where the window server refuses. That is the screenshot
// in the pull request.
//
// It skips where there is no GPU or no window server. macOS only.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) &&    \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/plugins/floating_panel.h>

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace g = afterhours::graphics;
namespace fp = afterhours::floating_panel;
using afterhours::Color;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    std::fprintf(stderr, "  FAIL: %s\n", what);
    failures++;
  }
}

static afterhours::Font face;

static void pump(double seconds = 0.25) {
  const NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];
  while ([until timeIntervalSinceNow] > 0) {
    @autoreleasepool {
      NSEvent *event =
          [NSApp nextEventMatchingMask:NSEventMaskAny
                             untilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]
                                inMode:NSDefaultRunLoopMode
                               dequeue:YES];
      if (event)
        [NSApp sendEvent:event];
      [NSApp updateWindows];
    }
  }
}

static void text(const std::string &s, float x, float y, float size,
                 Color colour) {
  afterhours::draw_text_ex(face, s.c_str(), {x, y}, size, 1.f, colour);
}

static void scene(int w, int h) {
  const Color ink{233, 236, 244, 255};
  const Color muted{148, 155, 172, 255};
  afterhours::draw_rectangle(RectangleType{0, 0, static_cast<float>(w),
                                           static_cast<float>(h)},
                             Color{26, 28, 37, 255});
  text("Live agents", 22, 20, 25, ink);
  text("floats beside other apps", 22, 54, 16, muted);
  struct Row {
    const char *name;
    const char *doing;
    Color dot;
  };
  const Row rows[] = {
      {"colour emoji", "atlas flushed, frame identical", {86, 205, 130, 255}},
      {"second window", "this panel, its own queue", {110, 170, 255, 255}},
      {"native island", "waiting on a rect", {240, 190, 90, 255}},
      {"compiled library", "archive registration", {190, 140, 255, 255}},
  };
  float y = 102;
  for (const Row &row : rows) {
    afterhours::draw_rectangle_rounded(
        RectangleType{16, y, static_cast<float>(w) - 32, 66}, 0.16f, 8,
        Color{38, 41, 55, 255});
    afterhours::draw_circle_v(Vector2Type{40, y + 33}, 6, row.dot);
    text(row.name, 60, y + 11, 19, ink);
    text(row.doing, 60, y + 37, 15, muted);
    y += 78;
  }
  text("nonactivating · all spaces · own input", 22,
       static_cast<float>(h) - 36, 15, muted);
}

static bool write_window_png(NSWindow *window, const char *path) {
  // CGWindowListCreateImage was obsoleted in macOS 15 and
  // ScreenCaptureKit is an async permission flow, which is a lot of
  // machinery for a screenshot. screencapture by window id is the same
  // picture, and where the machine refuses it the target is written
  // instead and the test says which.
  const std::string command = "/usr/sbin/screencapture -x -o -l " +
                              std::to_string([window windowNumber]) + " '" +
                              path + "' 2>/dev/null";
  if (std::system(command.c_str()) != 0)
    return false;
  std::error_code ec;
  return std::filesystem::file_size(path, ec) > 1000;
}

int main(int argc, char **argv) {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
  }
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 320;
  cfg.height = 200;
  cfg.title = "panel test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  face = afterhours::load_font_from_file(
      (std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
       "AtkinsonHyperlegible-Regular.ttf")
          .c_str());
  check(fp::supported(), "a panel is supported here");

  const bool was_active = [NSApp isActive];
  auto panel = fp::FloatingPanel::open({.title = "Live agents",
                                        .width = 380,
                                        .height = 460,
                                        .x = 120,
                                        .y = 90});
  if (!panel) {
    std::printf("SKIP: no window server to make a panel on\n");
    return 0;
  }
  pump();
  NSWindow *window = (__bridge NSWindow *)panel->native_window();
  check(window != nil, "the panel is a native window");
  check(([window styleMask] & NSWindowStyleMaskNonactivatingPanel) != 0,
        "nonactivating, in the style mask");
  check(![window hidesOnDeactivate],
        "stays up while the reader works elsewhere");
  check(([window collectionBehavior] &
         NSWindowCollectionBehaviorCanJoinAllSpaces) != 0,
        "joins other apps' spaces");
  check(([window collectionBehavior] &
         NSWindowCollectionBehaviorFullScreenAuxiliary) != 0,
        "including a full-screen one");
  check([window level] == NSFloatingWindowLevel, "floats");
  check(![window canBecomeMainWindow], "never the main window");
  check(![window canBecomeKeyWindow],
        "and does not take the keyboard unasked");
  if (!was_active)
    check(![NSApp isActive], "showing it did not activate the app");
  check(panel->is_open() && panel->visible(), "open and visible");
  check(panel->width() == 380 && panel->height() == 460, "its own size");
  check(panel->backing_scale() >= 1.f, "its own backing scale");
  std::printf("  panel %dx%d at %.1f, main surface 320x200\n", panel->width(),
              panel->height(), static_cast<double>(panel->backing_scale()));

  // Draw and present, then read the target back: the pixels are the
  // scene's, at the panel's size rather than the main surface's.
  const auto size = panel->begin();
  check(size && size->first == 380 && size->second == 460,
        "begin says the logical size to draw in");
  if (size)
    scene(size->first, size->second);
  check(panel->end_and_present(), "presented into its own layer");
  pump();
  const auto pixels = afterhours::capture_render_texture_rgba(panel->target());
  check(pixels.has_value(), "target read back");
  if (pixels) {
    check(pixels->width ==
              380 * static_cast<int>(panel->backing_scale() + 0.5f),
          "the target is at the backing scale");
    int green = 0;
    for (std::size_t i = 0; i + 3 < pixels->pixels.size(); i += 4)
      if (pixels->pixels[i + 1] > 160 && pixels->pixels[i + 1] > pixels->pixels[i] + 60)
        green++;
    check(green > 20, "the status dot drew");
  }

  // The main surface is still its own: a panel pass between frames does
  // not take the swapchain, the size or the next frame with it.
  g::begin_drawing();
  afterhours::draw_rectangle(RectangleType{0, 0, 320, 200},
                             Color{200, 40, 40, 255});
  g::end_drawing();
  const auto main_pixels =
      afterhours::capture_render_texture_rgba(g::metal_detail::g_headless_rt);
  check(main_pixels && main_pixels->width == 320 &&
            main_pixels->pixels[0] > 150 && main_pixels->pixels[1] < 90,
        "the main surface drew its own frame afterwards");

  // Input, handed to the view the way AppKit hands it, read back as a
  // queue in logical points with y down.
  (void)panel->poll_events();
  NSView *view = [window contentView];
  const NSPoint at = [view convertPoint:NSMakePoint(40, 50) toView:nil];
  const auto mouse = [&](NSEventType type) {
    return [NSEvent mouseEventWithType:type
                              location:at
                         modifierFlags:NSEventModifierFlagShift
                             timestamp:0
                          windowNumber:[window windowNumber]
                               context:nil
                           eventNumber:1
                            clickCount:1
                              pressure:1];
  };
  [view mouseDown:mouse(NSEventTypeLeftMouseDown)];
  [view mouseDragged:mouse(NSEventTypeLeftMouseDragged)];
  [view mouseUp:mouse(NSEventTypeLeftMouseUp)];
  [view rightMouseDown:mouse(NSEventTypeRightMouseDown)];
  [view keyDown:[NSEvent keyEventWithType:NSEventTypeKeyDown
                                 location:at
                            modifierFlags:0
                                timestamp:0
                             windowNumber:[window windowNumber]
                                  context:nil
                               characters:@"x"
              charactersIgnoringModifiers:@"x"
                                isARepeat:NO
                                  keyCode:7]];
  [view keyDown:[NSEvent keyEventWithType:NSEventTypeKeyDown
                                 location:at
                            modifierFlags:NSEventModifierFlagCommand
                                timestamp:0
                             windowNumber:[window windowNumber]
                                  context:nil
                               characters:@"x"
              charactersIgnoringModifiers:@"x"
                                isARepeat:NO
                                  keyCode:7]];
  std::vector<fp::Event> events = panel->poll_events();
  check(events.size() == 6, "six events, in order, none lost between frames");
  if (events.size() == 6) {
    check(events[0].kind == fp::EventKind::MouseDown &&
              std::fabs(events[0].x - 40) < 1 && std::fabs(events[0].y - 50) < 1,
          "a press at the point it was pressed, y down");
    check((events[0].modifiers & AH_PANEL_SHIFT) != 0, "with its modifiers");
    check(events[1].kind == fp::EventKind::MouseDragged &&
              events[2].kind == fp::EventKind::MouseUp,
          "drag and release follow it");
    check(events[3].button == 1, "the right button is its own");
    check(events[4].kind == fp::EventKind::KeyDown && events[4].text == "x",
          "a key says what it typed");
    check(events[5].text.empty() &&
              (events[5].modifiers & AH_PANEL_COMMAND) != 0,
          "and a chord typed nothing");
  }
  check(panel->poll_events().empty(), "the queue drains");

  // Resize is an event and a new target, not a stretched old one.
  panel->resize(420, 320);
  pump(0.1);
  events = panel->poll_events();
  bool resized = false;
  for (const fp::Event &e : events)
    resized = resized || (e.kind == fp::EventKind::Resized && e.width == 420);
  check(resized, "a resize arrives as an event");
  const auto smaller = panel->begin();
  check(smaller && smaller->first == 420 && smaller->second == 320,
        "and the next frame draws at the new size");
  if (smaller)
    scene(smaller->first, smaller->second);
  check(panel->end_and_present(), "presented at the new size");
  pump();

  // Back to the photographed size, and a keyboard panel beside it.
  panel->resize(380, 460);
  pump(0.1);
  if (const auto again = panel->begin()) {
    scene(again->first, again->second);
    (void)panel->end_and_present();
  }
  pump(0.4);
  {
    auto palette = fp::FloatingPanel::open({.title = "Catch up",
                                            .width = 300,
                                            .height = 180,
                                            .takes_keyboard = true});
    check(palette.has_value(), "a second panel is a second panel");
    if (palette) {
      NSWindow *other = (__bridge NSWindow *)palette->native_window();
      check(other != window && [other canBecomeKeyWindow],
            "which may take the keyboard when asked");
      check(palette->width() == 300 && panel->width() == 380,
            "and neither size is the other's");
    }
  }

  // The reader closing it is an event; the object survives to be shown.
  (void)panel->poll_events();
  [[window delegate] windowShouldClose:window];
  events = panel->poll_events();
  check(!events.empty() && events[0].kind == fp::EventKind::Closed,
        "closing arrives as an event");
  check(!panel->is_open(), "and it is closed");
  panel->show();
  pump(0.2);
  check(panel->is_open() && panel->visible(), "and can be shown again");
  if (const auto again = panel->begin()) {
    scene(again->first, again->second);
    (void)panel->end_and_present();
  }
  pump(0.4);

  for (int i = 1; i + 1 < argc; i++)
    if (std::string(argv[i]) == "--png") {
      const bool photographed = write_window_png(window, argv[i + 1]);
      std::printf("  screenshot: %s\n",
                  photographed ? "the panel window itself"
                               : "the target it presented");
      check(photographed || afterhours::capture_render_texture(
                                 panel->target(), argv[i + 1]),
            "screenshot written");
    }

  std::printf("floating_panel_test: %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}
