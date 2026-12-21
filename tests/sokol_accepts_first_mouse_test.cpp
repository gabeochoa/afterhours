// Gap #670: the canvas takes the first press.
//
// AppKit deciding what to do with a press on an inactive window is Apple's
// documented behaviour; the library's half is that sokol's content view
// answers acceptsFirstMouse: at all, and answers what the config said.
// That is checked here on the class, and on a real window's real content
// view under AFTERHOURS_WINDOWED_TEST=1:
//
//   AFTERHOURS_WINDOWED_TEST=1 ./sokol_accepts_first_mouse_test
//   AFTERHOURS_WINDOWED_TEST=1 AFTERHOURS_TEST_ACCEPTS_FIRST_MOUSE=0 \
//       ./sokol_accepts_first_mouse_test
//
// What neither arm does is deactivate the app and press it from outside:
// that needs another process, the window server's cursor and an
// Accessibility grant, which is the native driver's job (gap #667), and a
// test that steals focus on a shared machine to re-prove AppKit's own
// contract would not survive contact with CI.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__APPLE__) && defined(__OBJC__)
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#endif

namespace g = afterhours::graphics;

extern "C" void metal_set_accepts_first_mouse(bool accepts);
extern "C" bool metal_accepts_first_mouse(void);
extern "C" bool metal_accepts_first_mouse_installed(void);

static int checks = 0;
static int failures = 0;
static void check(bool condition, const char *message) {
  ++checks;
  if (condition)
    return;
  ++failures;
  std::fprintf(stderr, "FAIL: %s\n", message);
}

#if defined(__APPLE__) && defined(__OBJC__)
static bool own_method(Class cls, SEL selector) {
  unsigned int count = 0;
  Method *methods = class_copyMethodList(cls, &count);
  bool found = false;
  for (unsigned int i = 0; i < count; ++i)
    found = found || method_getName(methods[i]) == selector;
  free(methods);
  return found;
}

static void check_the_class() {
  Class view = NSClassFromString(@"_sapp_macos_view");
  check(view != nil, "sokol's view class is where the library thinks it is");
  if (!view)
    return;
  const SEL selector = @selector(acceptsFirstMouse:);
  check(!own_method(view, selector),
        "and it does not answer acceptsFirstMouse: before the library asks "
        "it to, which is the gap");
  check(g::RunConfig{}.accepts_first_mouse,
        "a canvas takes the first press unless the app says otherwise");

  metal_set_accepts_first_mouse(true);
  check(metal_accepts_first_mouse_installed(), "the method went on");
  check(own_method(view, selector), "on sokol's view, not on NSView");
  check(![[[NSView alloc] init] acceptsFirstMouse:nil],
        "so every other view in the process keeps AppKit's default");

  // An uninitialised instance is enough to ask: the answer is the setting,
  // and making a Metal view to read a bool would need a device in CI. The
  // windowed half asks the real content view.
  id canvas = [view alloc];
  check([canvas acceptsFirstMouse:nil], "the canvas says yes");
  metal_set_accepts_first_mouse(false);
  check(![canvas acceptsFirstMouse:nil],
        "and no when the config says no, without reinstalling anything");
  check(!metal_accepts_first_mouse(), "the setting reads back");
  metal_set_accepts_first_mouse(true);
  check([canvas acceptsFirstMouse:nil], "and yes again");
}

static void check_windowed(bool accepts) {
  int frames = 0;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(20);
  g::RunConfig cfg;
  cfg.width = 420;
  cfg.height = 280;
  cfg.title = "afterhours first mouse test";
  cfg.target_fps = 0;
  cfg.accepts_first_mouse = accepts;
  cfg.frame = [&] {
    ++frames;
    g::begin_drawing();
    g::clear_background(ColorType{40, 120, 90, 255});
    g::end_drawing();
    if (frames < 5 && std::chrono::steady_clock::now() < deadline)
      return;
    // sapp_run never returns on macOS, so the verdict is reached here.
    NSWindow *window = (__bridge NSWindow *)sapp_macos_get_window();
    NSView *content = [window contentView];
    std::printf("windowed arm %s: content view %s acceptsFirstMouse=%d\n",
                accepts ? "accepts" : "refuses",
                [NSStringFromClass([content class]) UTF8String],
                [content acceptsFirstMouse:nil] ? 1 : 0);
    check(window != nil && content != nil, "a real window with a canvas");
    check([content isKindOfClass:NSClassFromString(@"_sapp_macos_view")],
          "the view the method went on is the one in the window");
    check([content acceptsFirstMouse:nil] == (accepts ? YES : NO),
          "and it answers what RunConfig said");
    std::printf("%d/%d checks passed\n", checks - failures, checks);
    std::fflush(stdout);
    if (failures)
      std::_Exit(1);
    g::request_quit();
  };
  g::run(cfg);
}
#endif

int main() {
#if defined(__APPLE__) && defined(__OBJC__)
  check_the_class();
  const char *windowed = std::getenv("AFTERHOURS_WINDOWED_TEST");
  if (windowed && std::strcmp(windowed, "1") == 0) {
    const char *arm = std::getenv("AFTERHOURS_TEST_ACCEPTS_FIRST_MOUSE");
    check_windowed(!(arm && std::strcmp(arm, "0") == 0));
  } else {
    std::printf("windowed half skipped: set AFTERHOURS_WINDOWED_TEST=1\n");
  }
#endif
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}
