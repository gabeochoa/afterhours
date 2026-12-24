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

// Default run checks the class only. AFTERHOURS_WINDOWED_TEST=1 (plus
// AFTERHOURS_TEST_ACCEPTS_FIRST_MOUSE=0 for the off arm) uses a real window;
// neither presses from outside, which needs #667's driver and focus theft.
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
  check(own_method(view, selector), "on sokol's view, not on NSView");
  check(![[[NSView alloc] init] acceptsFirstMouse:nil],
        "so every other view in the process keeps AppKit's default");

  id canvas = [view alloc];
  check([canvas acceptsFirstMouse:nil], "the canvas says yes");
  metal_set_accepts_first_mouse(false);
  check(![canvas acceptsFirstMouse:nil],
        "and no when the config says no, without reinstalling anything");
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
