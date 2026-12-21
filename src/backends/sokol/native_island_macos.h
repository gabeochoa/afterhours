#pragma once

// The macOS adapter for native islands: a container view per island,
// clipped to what layout says is on screen, masked where the canvas
// painted after it, ordered by layer, and handed the first responder
// when the tree says it holds focus.
//
// Included by capture_impl.h, the sokol implementation unit. It knows
// frames and views and nothing about entities; native_island.h decided
// everything it is told here.

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <map>
#include <vector>

#include "../../plugins/ui/native_island_bridge.h"

// Flipped, so inside an island y runs the way layout published it, and
// clipped, so a page scrolled half out of its pane is half a page rather
// than a page over the sidebar.
@interface AhIslandContainer : NSView
@end

@implementation AhIslandContainer
- (BOOL)isFlipped {
  return YES;
}
@end

namespace ah_islands_macos {

inline std::map<void *, NSView *> &containers() {
  static std::map<void *, NSView *> placed;
  return placed;
}

// A rect layout published, in the parent's own coordinates. Sokol's
// content view is not flipped and a test's may be, so this asks rather
// than assumes.
inline NSRect in_parent(NSView *parent, AhIslandRect r) {
  if ([parent isFlipped])
    return NSMakeRect(r.x, r.y, r.width, r.height);
  return NSMakeRect(r.x, [parent bounds].size.height - r.y - r.height,
                    r.width, r.height);
}

inline bool is_or_inside(NSResponder *responder, NSView *view) {
  if (![responder isKindOfClass:[NSView class]])
    return false;
  for (NSView *at = (NSView *)responder; at; at = [at superview])
    if (at == view)
      return true;
  return false;
}

// The canvas painted a popover over one corner of a web pane, and a
// subview is above the whole canvas, so without this the popover is
// behind the page. A mask is the honest version of hiding the pane:
// even-odd over the container, occluders cut out, everything else still
// live and still taking its own clicks. Rounded corners on an occluder
// are squared here, which shows a few pixels of page in a corner the
// canvas left empty anyway.
inline void mask_occluders(NSView *container,
                           const AhIslandPlacement &placement) {
  if (placement.occluder_count <= 0) {
    container.layer.mask = nil;
    return;
  }
  CAShapeLayer *mask = [CAShapeLayer layer];
  mask.frame = container.bounds;
  mask.fillRule = kCAFillRuleEvenOdd;
  CGMutablePathRef path = CGPathCreateMutable();
  CGPathAddRect(path, nullptr, container.bounds);
  for (int i = 0; i < placement.occluder_count; i++) {
    const AhIslandRect &o = placement.occluders[i];
    CGPathAddRect(path, nullptr,
                  CGRectMake(o.x - placement.visible_rect.x,
                             o.y - placement.visible_rect.y, o.width,
                             o.height));
  }
  mask.path = path;
  CGPathRelease(path);
  container.layer.mask = mask;
}

} // namespace ah_islands_macos

extern "C" {

bool ah_islands_place(void *native_window,
                      const AhIslandPlacement *placements, int count) {
  if (![NSThread isMainThread])
    return false;
  NSWindow *window = native_window
                         ? (__bridge NSWindow *)native_window
                         : (__bridge NSWindow *)sapp_macos_get_window();
  if (!window || ![window contentView])
    return false;
  NSView *parent = [window contentView];
  auto &containers = ah_islands_macos::containers();

  // What went away comes out first, so a screen change does not leave a
  // page floating over the new one for a frame.
  for (auto it = containers.begin(); it != containers.end();) {
    bool still = false;
    for (int i = 0; i < count; i++)
      still = still || placements[i].view == it->first;
    if (still) {
      ++it;
      continue;
    }
    [it->second removeFromSuperview];
#if !__has_feature(objc_arc)
    [it->second release];
#endif
    it = containers.erase(it);
  }

  // Layer order, document order inside one: adding a subview that is
  // already there moves it to the top, so one pass in paint order is the
  // order they end up in.
  std::vector<const AhIslandPlacement *> order;
  for (int i = 0; i < count; i++)
    if (placements[i].view)
      order.push_back(&placements[i]);
  std::stable_sort(order.begin(), order.end(),
                   [](const AhIslandPlacement *a, const AhIslandPlacement *b) {
                     return a->layer < b->layer;
                   });

  for (const AhIslandPlacement *placement : order) {
    NSView *host = (__bridge NSView *)placement->view;
    NSView *container = containers[placement->view];
    if (!container) {
      container = [[AhIslandContainer alloc] initWithFrame:NSZeroRect];
      [container setWantsLayer:YES];
      container.layer.masksToBounds = YES;
      containers[placement->view] = container;
    }
    [container setFrame:ah_islands_macos::in_parent(parent,
                                                     placement->visible_rect)];
    [container setHidden:!placement->visible];
    if ([host superview] != container)
      [container addSubview:host];
    // The view keeps the size layout gave the node and sits at the offset
    // the clip implies, so a scrolled page does not reflow to the part
    // of it that shows.
    [host setFrame:NSMakeRect(placement->rect.x - placement->visible_rect.x,
                              placement->rect.y - placement->visible_rect.y,
                              placement->rect.width, placement->rect.height)];
    [host setAutoresizingMask:NSViewNotSizable];
    if (placement->name && ![[host accessibilityLabel] length])
      [host setAccessibilityLabel:[NSString
                                      stringWithUTF8String:placement->name]];
    ah_islands_macos::mask_occluders(container, *placement);
    [parent addSubview:container];

    if (placement->focused && placement->visible) {
      if (!ah_islands_macos::is_or_inside([window firstResponder], host))
        [window makeFirstResponder:host];
    } else if (ah_islands_macos::is_or_inside([window firstResponder], host)) {
      // Focus moved back into the tree, so the keyboard does too. Left
      // alone, a web pane keeps taking keys for a field nobody is in.
      [window makeFirstResponder:parent];
    }
  }
  return true;
}

void ah_islands_detach_all() {
  auto &containers = ah_islands_macos::containers();
  for (auto &[view, container] : containers) {
    (void)view;
    [container removeFromSuperview];
#if !__has_feature(objc_arc)
    [container release];
#endif
  }
  containers.clear();
}

} // extern "C"

#endif // __APPLE__ && AFTER_HOURS_USE_METAL
