#pragma once

#if defined(__APPLE__) && defined(AFTER_HOURS_USE_METAL)

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <map>
#include <vector>

#include "../../plugins/ui/native_island_bridge.h"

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

inline void remove_container(NSView *container) {
  [container removeFromSuperview];
#if !__has_feature(objc_arc)
  [container release];
#endif
}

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

// A subview sits above the whole canvas, so occluders are cut out even-odd; rounded corners square off.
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

  for (auto it = containers.begin(); it != containers.end();) {
    bool still = false;
    for (int i = 0; i < count; i++)
      still = still || placements[i].view == it->first;
    if (still) {
      ++it;
      continue;
    }
    ah_islands_macos::remove_container(it->second);
    it = containers.erase(it);
  }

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
    // Keep the node size and clip offset so a scrolled page doesn't reflow.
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
      [window makeFirstResponder:parent];
    }
  }
  return true;
}

void ah_islands_detach_all() {
  auto &containers = ah_islands_macos::containers();
  for (auto &[view, container] : containers) {
    (void)view;
    ah_islands_macos::remove_container(container);
  }
  containers.clear();
}

} // extern "C"

#endif // __APPLE__ && AFTER_HOURS_USE_METAL
