// native_island_macos_test.cpp
// A real WKWebView in a real NSWindow, placed by layout: clipped by its
// container, masked where a popover painted over it, handed the first
// responder when the tree says it holds focus and giving it back when
// focus moves on. Sokol is headless and the window is the test's own,
// because apply() takes a window exactly so a panel or a test can name
// one; in an app it is sokol's.
//
// With --png it writes the UI frame with the web view's own snapshot at
// the rect the adapter placed it in. A photograph of the window needs a
// screen-recording grant this test does not ask for, so the picture is
// the two halves at the geometry the checks asserted, and says so.
//
// It skips where there is no GPU, no window server or no WebKit page.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) &&    \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/native_island.h>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <WebKit/WebKit.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace g = afterhours::graphics;
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    std::fprintf(stderr, "  FAIL: %s\n", what);
    failures++;
  }
}

static constexpr int W = 880;
static constexpr int H = 560;

static void pump(double seconds) {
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

static ComponentConfig placed(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_corner_radius(0);
}

static bool near(double a, double b) { return std::fabs(a - b) < 1.5; }

int main(int argc, char **argv) {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
  }
  if (![NSScreen mainScreen]) {
    std::printf("SKIP: no window server\n");
    return 0;
  }
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "island test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const afterhours::Font face = afterhours::load_font_from_file(
      (std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
       "AtkinsonHyperlegible-Regular.ttf")
          .c_str());

  NSWindow *window = [[NSWindow alloc]
      initWithContentRect:NSMakeRect(100, 100, W, H)
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable
                  backing:NSBackingStoreBuffered
                    defer:NO];
  [window setTitle:@"Companion"];
  [window orderFrontRegardless];

  WKWebView *web =
      [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, 600, 420)];
  [web loadHTMLString:
           @"<html><head><meta charset='utf-8'><style>"
           @"body{font:15px -apple-system;margin:0;padding:28px 32px;"
           @"color:#1c1e26;background:#fdfdfc}"
           @"h1{font-size:26px;margin:0 0 6px} .sub{color:#6b7080;margin-bottom:22px}"
           @"p{line-height:1.55;color:#343845}"
           @".bars{display:flex;gap:10px;align-items:flex-end;height:120px;margin:24px 0 8px}"
           @".b{flex:1;border-radius:6px 6px 0 0;background:#4c7dd9}"
           @"button{font:600 14px -apple-system;background:#1c1e26;color:white;"
           @"border:0;border-radius:8px;padding:9px 16px}"
           @"</style></head><body>"
           @"<h1>Weekly creators</h1><div class='sub'>A real WKWebView, in a pane</div>"
           @"<p>The platform rendered this page, its text, its button and its "
           @"scrolling. The library decided where it is, what clips it, what "
           @"paints over it and when it has the keyboard.</p>"
           @"<div class='bars'><div class='b' style='height:38%'></div>"
           @"<div class='b' style='height:55%'></div><div class='b' style='height:47%'></div>"
           @"<div class='b' style='height:72%;background:#39a86b'></div>"
           @"<div class='b' style='height:64%'></div>"
           @"<div class='b' style='height:92%;background:#39a86b'></div></div>"
           @"<p><button>Open report</button></p></body></html>"
              baseURL:nil];
  for (int i = 0; i < 40 && [web isLoading]; i++)
    pump(0.1);
  pump(0.4);

  RectangleType island_rect{};
  {
    ImmTestHarness h;
    h.context().screen_width = W;
    h.context().screen_height = H;
    div(h.context(), mk(h.root(), 0),
        placed(0, 0, W, H).with_custom_background(Color{25, 27, 36, 255}));
    auto pane = native_view(
        h.context(), mk(h.root(), 1), placed(240, 90, 600, 420),
        {.view = (__bridge void *)web, .name = "web_pane"});
    div(h.context(), mk(h.root(), 2),
        placed(660, 50, 190, 130)
            .with_custom_background(Color{44, 48, 66, 255})
            .with_render_layer(10)
            .with_debug_name("popover"));
    h.layout_only(false, {W, H});
    h.context().focus_id = pane.ent().id;
    native_islands::publish(h.context());
    check(native_islands::apply((__bridge void *)window),
          "the adapter placed it in the named window");
    pump(0.2);

    const auto *resolved = native_islands::find("web_pane");
    check(resolved != nullptr && resolved->occluders.size() == 1,
          "the popover is the one occluder");
    if (resolved)
      island_rect = resolved->visible_rect;
    NSView *container = [web superview];
    check(container != nil && [container superview] == [window contentView],
          "the page is in the window, in a container of its own");
    if (container) {
      const NSRect frame = [container frame];
      // AppKit y up, layout y down: 560 - 90 - 420 = 50.
      check(near(frame.origin.x, 240) && near(frame.origin.y, 50) &&
                near(frame.size.width, 600) && near(frame.size.height, 420),
            "at the rect layout resolved, converted once");
      check(container.layer.masksToBounds, "clipped to what shows");
      check(container.layer.mask != nil,
            "and masked where the popover painted");
      check(near([web frame].size.width, 600),
            "the page keeps the node's size, not the visible part's");
    }
    {
      bool inside = false;
      if ([[window firstResponder] isKindOfClass:[NSView class]])
        for (NSView *at = (NSView *)[window firstResponder]; at;
             at = [at superview])
          inside = inside || at == web;
      check(inside, "focus in the tree is the first responder");
    }
    std::printf("  first responder after focus: %s\n",
                [NSStringFromClass([[window firstResponder] class]) UTF8String]);

    // Focus moves back into the tree and the keyboard follows it.
    h.context().focus_id = h.context().ROOT;
    native_islands::publish(h.context());
    native_islands::apply((__bridge void *)window);
    check([window firstResponder] == [window contentView],
          "and given back when focus moves on");
  }

  // A clean frame for the picture, and the page's own snapshot.
  __block NSImage *snapshot = nil;
  __block bool done = false;
  [web takeSnapshotWithConfiguration:nil
                   completionHandler:^(NSImage *image, NSError *error) {
                     (void)error;
                     snapshot = [image retain]; // the pump drains pools
                     done = true;
                   }];
  for (int i = 0; i < 50 && !done; i++)
    pump(0.1);
  if (!snapshot) {
    std::printf("SKIP: WebKit would not snapshot the page\n");
    return failures ? 1 : 0;
  }
  check([snapshot size].width > 100, "the page rendered something");
  const std::filesystem::path shot =
      std::filesystem::temp_directory_path() / "ah-island-web.png";
  {
    NSBitmapImageRep *rep =
        [NSBitmapImageRep imageRepWithData:[snapshot TIFFRepresentation]];
    NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG
                                    properties:@{}];
    check([png writeToFile:[NSString stringWithUTF8String:shot.c_str()]
                atomically:YES],
          "snapshot written");
  }

  {
    ImmTestHarness h;
    h.context().screen_width = W;
    h.context().screen_height = H;
    div(h.context(), mk(h.root(), 0),
        placed(0, 0, W, H).with_custom_background(Color{25, 27, 36, 255}));
    div(h.context(), mk(h.root(), 1),
        placed(0, 0, 216, H).with_custom_background(Color{31, 34, 46, 255}));
    div(h.context(), mk(h.root(), 2),
        placed(24, 28, 170, 34)
            .with_transparent_bg()
            .with_label("Companion")
            .with_font_size(24.f)
            .with_custom_text_color(Color{235, 238, 246, 255}));
    const char *rows[] = {"Thread", "Report", "Diff", "Task", "Artifact"};
    for (int i = 0; i < 5; i++)
      div(h.context(), mk(h.root(), 3 + i),
          placed(16, 92 + i * 52, 184, 42)
              .with_custom_background(i == 1 ? Color{52, 62, 96, 255}
                                             : Color{31, 34, 46, 255})
              .with_label(rows[i])
              .with_font_size(17.f)
              .with_custom_text_color(Color{205, 210, 224, 255}));
    div(h.context(), mk(h.root(), 9),
        placed(240, 34, 500, 34)
            .with_transparent_bg()
            .with_label("Report - native island")
            .with_font_size(20.f)
            .with_custom_text_color(Color{235, 238, 246, 255}));
    native_view(h.context(), mk(h.root(), 10), placed(240, 90, 600, 420),
                {.view = (__bridge void *)web, .name = "web_pane"});
    h.layout_only(false, {W, H});
    native_islands::publish(h.context());
    check(native_islands::apply((__bridge void *)window),
          "placed again for the clean frame");
    check([web superview].layer.mask == nil,
          "with no mask where nothing covers it");
    if (const auto *r = native_islands::find("web_pane"))
      island_rect = r->visible_rect;

    Entity &font_ent = EntityHelper::createPermanentEntity();
    auto &fm = font_ent.addComponent<FontManager>();
    fm.load_font(UIComponent::DEFAULT_FONT, face);
    fm.load_font(UIComponent::UNSET_FONT, face);
    const TextureType page = afterhours::load_texture(shot.c_str());
    check(page.view_id != 0, "the snapshot is a texture");
    g::begin_drawing();
    RenderImm<ui_test::TestInputAction> renderer;
    renderer.for_each_with_derived(h.root(), h.context(), fm, 0.f);
    afterhours::draw_texture_pro(
        page, RectangleType{0, 0, page.width, page.height}, island_rect,
        Vector2Type{0, 0}, 0.f, Color{255, 255, 255, 255});
    g::end_drawing();
    const auto pixels =
        afterhours::capture_render_texture_rgba(g::metal_detail::g_headless_rt);
    check(pixels.has_value(), "frame read back");
    if (pixels) {
      int light = 0;
      for (int y = 120; y < 480; y++)
        for (int x = 280; x < 800; x++) {
          const std::uint8_t *p =
              &pixels->pixels[(static_cast<std::size_t>(y) * W + x) * 4];
          if (p[0] > 220 && p[1] > 220)
            light++;
        }
      check(light > 20000, "the page is in the pane, not a blank rect");
    }
  }

  // What went away is detached.
  native_islands::detach();
  check([web superview] == nil || [[web superview] superview] == nil,
        "detaching takes it out of the window");

  for (int i = 1; i + 1 < argc; i++)
    if (std::string(argv[i]) == "--png")
      check(afterhours::capture_render_texture(g::metal_detail::g_headless_rt,
                                               argv[i + 1]),
            "screenshot written");

  std::printf("native_island_macos_test: %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}
