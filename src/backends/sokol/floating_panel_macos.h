#pragma once

// The macOS half of floating_panel.h: an NSPanel that does not activate
// its app, a CAMetalLayer the library's offscreen target is blitted
// into, and a queue of everything the panel was handed.
//
// Included by capture_impl.h, the sokol implementation unit, for the
// same reason the capture and window code is: it is the one unit a sokol
// game compiles as Objective-C++.
//
// Nothing here knows about the UI plugin, and nothing here touches
// sokol_app's window. The panel is a surface and a queue; making the UI
// systems lay out a second tree into it is the work docs/second_window.md
// prices, and it does not start by pretending this file did it.

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>

#include "../../plugins/floating_panel_bridge.h"

struct AhPanelState {
  NSPanel *panel = nil;
  NSView *view = nil;
  std::deque<AhPanelEvent> events;
  bool open = true;
  bool takes_keyboard = false;

  void push(AhPanelEvent event) {
    // A panel nobody polls -- hidden behind a modal, an app that stopped
    // drawing it -- must not grow a queue of mouse moves for an hour.
    // Moves are the flood and the least interesting, so they are what
    // goes; a press is never dropped to keep a hover.
    if (events.size() >= 512) {
      const auto move = std::find_if(events.begin(), events.end(),
                                     [](const AhPanelEvent &e) {
                                       return e.kind == AH_PANEL_MOUSE_MOVED;
                                     });
      if (move != events.end())
        events.erase(move);
      else if (event.kind == AH_PANEL_MOUSE_MOVED)
        return;
    }
    events.push_back(event);
  }
};

static std::uint32_t ah_panel_modifiers(NSEventModifierFlags flags) {
  std::uint32_t out = 0;
  if (flags & NSEventModifierFlagShift)
    out |= AH_PANEL_SHIFT;
  if (flags & NSEventModifierFlagControl)
    out |= AH_PANEL_CONTROL;
  if (flags & NSEventModifierFlagOption)
    out |= AH_PANEL_ALT;
  if (flags & NSEventModifierFlagCommand)
    out |= AH_PANEL_COMMAND;
  return out;
}

// Nonactivating is the whole point, and AppKit still asks: a panel that
// takes the keyboard has to say it can be key, and no panel is ever the
// main window of an app it is floating beside.
@interface AhFloatingPanel : NSPanel {
 @public
  BOOL takesKeyboard;
}
@end

@implementation AhFloatingPanel
- (BOOL)canBecomeKeyWindow {
  return takesKeyboard;
}
- (BOOL)canBecomeMainWindow {
  return NO;
}
@end

@interface AhPanelView : NSView <NSWindowDelegate> {
 @public
  AhPanelState *state;
}
@end

@implementation AhPanelView

// Y down from the top, like every rect the library draws. Converted
// here once rather than in each event.
- (BOOL)isFlipped {
  return YES;
}
- (BOOL)acceptsFirstResponder {
  return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
  (void)event;
  // The press that finds the panel is a press on the panel. Without
  // this the first click on a floating surface only raises it, which for
  // a panel that never activates its app is every click after any other.
  return YES;
}
- (CALayer *)makeBackingLayer {
  CAMetalLayer *layer = [CAMetalLayer layer];
  // Blitted into, not rendered into by a pass of its own.
  layer.framebufferOnly = NO;
  layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
  return layer;
}
- (void)updateTrackingAreas {
  [super updateTrackingAreas];
  for (NSTrackingArea *area in [self trackingAreas])
    [self removeTrackingArea:area];
  [self addTrackingArea:[[NSTrackingArea alloc]
                            initWithRect:[self bounds]
                                 options:NSTrackingMouseMoved |
                                         NSTrackingActiveAlways |
                                         NSTrackingInVisibleRect
                                   owner:self
                                userInfo:nil]];
}

- (AhPanelEvent)eventFor:(NSEvent *)event kind:(int)kind {
  AhPanelEvent out{};
  out.kind = kind;
  const NSPoint at = [self convertPoint:[event locationInWindow] fromView:nil];
  out.x = static_cast<float>(at.x);
  out.y = static_cast<float>(at.y);
  out.modifiers = ah_panel_modifiers([event modifierFlags]);
  return out;
}
- (void)pushMouse:(NSEvent *)event kind:(int)kind button:(int)button {
  if (!state)
    return;
  AhPanelEvent out = [self eventFor:event kind:kind];
  out.button = button;
  state->push(out);
}
- (void)mouseMoved:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_MOVED button:0];
}
- (void)mouseDown:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_DOWN button:0];
}
- (void)mouseUp:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_UP button:0];
}
- (void)mouseDragged:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_DRAGGED button:0];
}
- (void)rightMouseDown:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_DOWN button:1];
}
- (void)rightMouseUp:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_UP button:1];
}
- (void)rightMouseDragged:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_DRAGGED button:1];
}
- (void)otherMouseDown:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_DOWN button:2];
}
- (void)otherMouseUp:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_UP button:2];
}
- (void)otherMouseDragged:(NSEvent *)e {
  [self pushMouse:e kind:AH_PANEL_MOUSE_DRAGGED button:2];
}
- (void)scrollWheel:(NSEvent *)e {
  if (!state)
    return;
  AhPanelEvent out = [self eventFor:e kind:AH_PANEL_SCROLL];
  // Points, with a wheel notch already the points AppKit says it is, so
  // the app does not need to know which device it was.
  out.dx = static_cast<float>([e scrollingDeltaX]);
  out.dy = static_cast<float>([e scrollingDeltaY]);
  state->push(out);
}
- (void)pushKey:(NSEvent *)e kind:(int)kind {
  if (!state)
    return;
  AhPanelEvent out{};
  out.kind = kind;
  out.key_code = [e keyCode];
  out.modifiers = ah_panel_modifiers([e modifierFlags]);
  // Text is what the key typed, and a chord typed nothing. Control
  // characters are the key code's business too.
  if (!(out.modifiers & (AH_PANEL_COMMAND | AH_PANEL_CONTROL))) {
    NSString *characters = [e characters];
    if ([characters length] && [characters characterAtIndex:0] >= 0x20 &&
        [characters characterAtIndex:0] != 0x7F) {
      const char *utf8 = [characters UTF8String];
      if (utf8)
        std::strncpy(out.text, utf8, sizeof(out.text) - 1);
    }
  }
  state->push(out);
}
- (void)keyDown:(NSEvent *)e {
  [self pushKey:e kind:AH_PANEL_KEY_DOWN];
}
- (void)keyUp:(NSEvent *)e {
  [self pushKey:e kind:AH_PANEL_KEY_UP];
}
- (void)setFrameSize:(NSSize)size {
  const NSSize was = [self frame].size;
  [super setFrameSize:size];
  if (state && (was.width != size.width || was.height != size.height)) {
    AhPanelEvent out{};
    out.kind = AH_PANEL_RESIZED;
    out.width = static_cast<int>(size.width);
    out.height = static_cast<int>(size.height);
    state->push(out);
  }
}

// The reader closing a panel is an event, not a destruction. The app
// owns the object and may show it again; AppKit releasing it under a
// C++ handle is how a close button becomes a crash.
- (BOOL)windowShouldClose:(NSWindow *)window {
  if (state) {
    state->open = false;
    AhPanelEvent out{};
    out.kind = AH_PANEL_CLOSED;
    state->push(out);
  }
  [window orderOut:nil];
  return NO;
}
- (void)windowDidBecomeKey:(NSNotification *)note {
  (void)note;
  if (state) {
    AhPanelEvent out{};
    out.kind = AH_PANEL_FOCUS_GAINED;
    state->push(out);
  }
}
- (void)windowDidResignKey:(NSNotification *)note {
  (void)note;
  if (state) {
    AhPanelEvent out{};
    out.kind = AH_PANEL_FOCUS_LOST;
    state->push(out);
  }
}
@end

extern "C" {

void *ah_panel_open(const AhPanelConfig *config) {
  if (!config || ![NSThread isMainThread])
    return nullptr;
  [NSApplication sharedApplication];
  NSScreen *screen = [NSScreen mainScreen];
  if (!screen)
    return nullptr; // no window server

  NSWindowStyleMask style = NSWindowStyleMaskTitled |
                            NSWindowStyleMaskNonactivatingPanel |
                            NSWindowStyleMaskUtilityWindow;
  if (config->flags & AH_PANEL_CLOSABLE)
    style |= NSWindowStyleMaskClosable;
  if (config->flags & AH_PANEL_RESIZABLE)
    style |= NSWindowStyleMaskResizable;

  const NSRect content = NSMakeRect(0, 0, config->width, config->height);
  AhFloatingPanel *panel =
      [[AhFloatingPanel alloc] initWithContentRect:content
                                         styleMask:style
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
  if (!panel)
    return nullptr;
  panel->takesKeyboard = (config->flags & AH_PANEL_TAKES_KEYBOARD) != 0;
  [panel setTitle:[NSString stringWithUTF8String:config->title ?: "Panel"]];
  [panel setReleasedWhenClosed:NO];
  [panel setHidesOnDeactivate:NO];
  [panel setFloatingPanel:(config->flags & AH_PANEL_ALWAYS_ON_TOP) != 0];
  [panel setLevel:(config->flags & AH_PANEL_ALWAYS_ON_TOP)
                      ? NSFloatingWindowLevel
                      : NSNormalWindowLevel];
  [panel setCollectionBehavior:(config->flags & AH_PANEL_JOINS_ALL_SPACES)
                                   ? (NSWindowCollectionBehaviorCanJoinAllSpaces |
                                      NSWindowCollectionBehaviorFullScreenAuxiliary)
                                   : NSWindowCollectionBehaviorMoveToActiveSpace];
  [panel setBackgroundColor:[NSColor blackColor]];
  [panel setAcceptsMouseMovedEvents:YES];
  [panel setContentMinSize:NSMakeSize(120, 80)];

  auto *state = new AhPanelState();
  state->panel = panel;
  state->takes_keyboard = panel->takesKeyboard;
  AhPanelView *view = [[AhPanelView alloc] initWithFrame:content];
  view->state = state;
  [view setWantsLayer:YES];
  [view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
  state->view = view;
  [panel setContentView:view];
  [panel setDelegate:view];
  if (state->takes_keyboard)
    [panel makeFirstResponder:view];

  const NSRect visible = [screen visibleFrame];
  const NSSize frame = [panel frame].size;
  NSPoint origin;
  if (config->x >= 0 && config->y >= 0) {
    // Given y down from the top of the screen, as drawn.
    origin = NSMakePoint([screen frame].origin.x + config->x,
                         NSMaxY([screen frame]) - config->y - frame.height);
  } else {
    origin = NSMakePoint(NSMaxX(visible) - frame.width - 24,
                         NSMaxY(visible) - frame.height - 24);
  }
  [panel setFrameOrigin:origin];
  [panel orderFrontRegardless];
  return state;
}

void ah_panel_close(void *handle) {
  auto *state = static_cast<AhPanelState *>(handle);
  if (!state)
    return;
  [state->panel setDelegate:nil];
  [state->panel orderOut:nil];
  ((AhPanelView *)state->view)->state = nullptr;
  [state->panel close];
#if !__has_feature(objc_arc)
  [state->view release];
  [state->panel release];
#endif
  delete state;
}

void ah_panel_set_visible(void *handle, bool visible) {
  auto *state = static_cast<AhPanelState *>(handle);
  if (!state)
    return;
  if (visible) {
    state->open = true;
    [state->panel orderFrontRegardless];
    if (state->takes_keyboard)
      [state->panel makeKeyWindow];
  } else {
    [state->panel orderOut:nil];
  }
}

void ah_panel_set_title(void *handle, const char *title) {
  auto *state = static_cast<AhPanelState *>(handle);
  if (state && title)
    [state->panel setTitle:[NSString stringWithUTF8String:title]];
}

void ah_panel_resize(void *handle, int width, int height) {
  auto *state = static_cast<AhPanelState *>(handle);
  if (state)
    [state->panel setContentSize:NSMakeSize(width, height)];
}

AhPanelGeometry ah_panel_geometry(void *handle) {
  auto *state = static_cast<AhPanelState *>(handle);
  AhPanelGeometry out{};
  out.backing_scale = 1.f;
  if (!state)
    return out;
  const NSSize size = [state->view bounds].size;
  out.width = static_cast<int>(size.width);
  out.height = static_cast<int>(size.height);
  out.backing_scale = static_cast<float>([state->panel backingScaleFactor]);
  out.open = state->open;
  out.visible = [state->panel isVisible];
  out.key = [state->panel isKeyWindow];
  return out;
}

int ah_panel_poll(void *handle, AhPanelEvent *out, int capacity) {
  auto *state = static_cast<AhPanelState *>(handle);
  if (!state || !out || capacity <= 0)
    return 0;
  int n = 0;
  while (n < capacity && !state->events.empty()) {
    out[n++] = state->events.front();
    state->events.pop_front();
  }
  return n;
}

bool ah_panel_present(void *handle, std::uint32_t sokol_image_id, int width,
                      int height) {
  auto *state = static_cast<AhPanelState *>(handle);
  if (!state || !sokol_image_id || width <= 0 || height <= 0 || !sg_isvalid())
    return false;
  // The caller has committed sokol: the pass that drew the panel reaches
  // the GPU at commit, and the blit below is on sokol's queue behind it.
  // Committing here again would be a commit with no command buffer,
  // which sokol asserts on rather than ignores.
  const sg_mtl_image_info info = sg_mtl_query_image_info({sokol_image_id});
  id<MTLTexture> source = (__bridge id<MTLTexture>)info.tex[info.active_slot];
  CAMetalLayer *layer = (CAMetalLayer *)[state->view layer];
  if (!source || ![layer isKindOfClass:[CAMetalLayer class]])
    return false;
  if (!layer.device)
    layer.device = (__bridge id<MTLDevice>)sg_mtl_device();
  layer.contentsScale = [state->panel backingScaleFactor];
  if (layer.drawableSize.width != width || layer.drawableSize.height != height)
    layer.drawableSize = CGSizeMake(width, height);
  id<CAMetalDrawable> drawable = [layer nextDrawable];
  if (!drawable)
    return false;
  id<MTLCommandQueue> queue =
      (__bridge id<MTLCommandQueue>)sg_mtl_command_queue();
  id<MTLCommandBuffer> command = [queue commandBuffer];
  id<MTLBlitCommandEncoder> blit = [command blitCommandEncoder];
  [blit copyFromTexture:source
            sourceSlice:0
            sourceLevel:0
           sourceOrigin:MTLOriginMake(0, 0, 0)
             sourceSize:MTLSizeMake(std::min<NSUInteger>(width, [source width]),
                                    std::min<NSUInteger>(height, [source height]),
                                    1)
              toTexture:drawable.texture
       destinationSlice:0
       destinationLevel:0
      destinationOrigin:MTLOriginMake(0, 0, 0)];
  [blit endEncoding];
  [command presentDrawable:drawable];
  [command commit];
  return true;
}

void *ah_panel_native_window(void *handle) {
  auto *state = static_cast<AhPanelState *>(handle);
  return state ? (__bridge void *)state->panel : nullptr;
}

} // extern "C"

#endif // __APPLE__ && AFTER_HOURS_USE_METAL
