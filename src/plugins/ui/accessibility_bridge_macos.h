#pragma once

// The macOS adapter: one NSAccessibilityElement per published element,
// hung off the accessibilityChildren of the view the canvas is drawn in,
// which is exactly the case Apple's header describes -- "if a single
// NSView subclass draws 4 buttons, it would vend 4
// NSAccessibilityElements as accessibilityChildren".
//
// Objective-C++ rather than the runtime C API gestures_macos.h uses. A
// pinch monitor is one message send; this is a subclass with six methods,
// typed values and notifications, and spelling that out through
// objc_allocateClassPair would save a .mm at the cost of nobody being
// able to review what it tells VoiceOver. So it lives in an
// implementation unit: the sokol one includes it for its consumers, and a
// raylib app adds a .mm of its own containing this include and passes
// raylib::GetWindowHandle() to apply(). One unit per binary, or the class below
// is defined twice.
//
// The objects outlive a frame, which is the whole design. Identity comes
// from the entity handle, a sync diffs against what it last told AppKit,
// and a frame where nothing moved sends no messages and posts nothing.
// Pure frame movement is silent too: a scrolling list changes every row's
// frame sixty times a second, assistive technology reads frames when it
// needs them, and a layout notification per scroll frame would have it
// re-reading the screen instead of following the cursor. Structure,
// names and roles get one layout notification for the sync; a value gets
// its own; focus gets its own.
//
// Setting accessibilityChildren on a view replaces what AppKit would
// have derived from its subviews, and clearing it again doesn't bring
// them back -- both measured, neither documented anywhere obvious. A
// native island in the same window would go silent the moment the canvas
// started talking. So every sync derives the native children from the
// subviews the way AppKit does and keeps them, after the canvas's own.

#if defined(__APPLE__)

#import <AppKit/AppKit.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "accessibility_bridge_seam.h"

namespace ah_at_macos {
inline AhAtActionFn &action_fn() {
  static AhAtActionFn fn = nullptr;
  return fn;
}
inline bool queue(std::uint64_t identity, int action) {
  return action_fn() && action_fn()(identity, action);
}
} // namespace ah_at_macos

@interface AhAtElementObject : NSAccessibilityElement
@property std::uint64_t ahIdentity;
@property BOOL ahPressable;
@property BOOL ahAdjustable;
@property BOOL ahFocusable;
// Focus as the library reported it, kept apart from the setter below so a
// sync doesn't queue the focus it's in the middle of publishing.
- (void)ahSetFocusedFromSync:(BOOL)focused;
@end

@implementation AhAtElementObject

- (void)ahSetFocusedFromSync:(BOOL)focused {
  [super setAccessibilityFocused:focused];
}

// The base class forwards these to a selector it hasn't got, so pressing
// a plain NSAccessibilityElement throws rather than refusing. Every one
// of them answers here, and an element that doesn't offer the action -- a
// line of text, a disabled button, a slider -- says no.
- (BOOL)accessibilityPerformPress {
  return self.ahPressable && ah_at_macos::queue(self.ahIdentity, AH_AT_PRESS);
}
- (BOOL)accessibilityPerformIncrement {
  return self.ahAdjustable &&
         ah_at_macos::queue(self.ahIdentity, AH_AT_INCREMENT);
}
- (BOOL)accessibilityPerformDecrement {
  return self.ahAdjustable &&
         ah_at_macos::queue(self.ahIdentity, AH_AT_DECREMENT);
}

// Assistive technology setting focus is a request, not a fact: it queues
// like a press, and the element reads as focused once the library has
// actually moved keyboard focus there and published it back. Clearing it
// has no counterpart in the library -- focus moves to something, it
// doesn't evaporate -- so that direction is dropped rather than faked.
- (void)setAccessibilityFocused:(BOOL)focused {
  if (focused && self.ahFocusable)
    ah_at_macos::queue(self.ahIdentity, AH_AT_FOCUS);
}

@end

namespace ah_at_macos {

struct Record {
  AhAtElementObject *object = nil;
  std::uint64_t parent = 0;
  std::vector<std::uint64_t> children;
  int role = AH_AT_TEXT;
  std::string name;
  std::string value;
  std::string description;
  std::string identifier;
  float x = 0, y = 0, width = 0, height = 0;
  bool enabled = true;
  bool focused = false;
  bool pressable = false;
  bool adjustable = false;
  bool focusable = false;
};

inline std::map<std::uint64_t, Record> &records() {
  static std::map<std::uint64_t, Record> placed;
  return placed;
}
// Not retained. The view belongs to a window the app owns, and holding it
// here would keep a closed window's content alive until somebody
// remembered to detach.
inline NSView *__unsafe_unretained &current_view() {
  static NSView *__unsafe_unretained view = nil;
  return view;
}
inline std::vector<std::uint64_t> &root_identities() {
  static std::vector<std::uint64_t> roots;
  return roots;
}
inline NSRect &last_bounds() {
  static NSRect bounds = NSZeroRect;
  return bounds;
}
inline bool &last_flipped() {
  static bool flipped = false;
  return flipped;
}
inline std::vector<void *> &native_identities() {
  static std::vector<void *> native;
  return native;
}

inline NSString *ns(const std::string &text) {
  return text.empty() ? nil
                      : [NSString stringWithUTF8String:text.c_str()];
}

// "42%" and "3 of 5" are the spellings the widgets publish, and AppKit
// wants the number with its range so it can say how far along a slider
// is. Anything else stays the string it was, including a value a caller
// overrode with words of their own.
struct Numeric {
  bool ok = false;
  double value = 0;
  bool ranged = false;
  double low = 0;
  double high = 0;
};
inline Numeric numeric(const std::string &text) {
  double first = 0, second = 0;
  char tail = 0;
  // The percent has to be there: sscanf counts the number it read before
  // failing on the literal, so "3 of 5" would otherwise read as 3%.
  if (!text.empty() && text.back() == '%' &&
      std::sscanf(text.c_str(), "%lf%%%c", &first, &tail) == 1)
    return {true, first, true, 0, 100};
  if (std::sscanf(text.c_str(), "%lf of %lf%c", &first, &second, &tail) == 2)
    return {true, first, true, 0, second};
  char *end = nullptr;
  first = std::strtod(text.c_str(), &end);
  if (end && *end == '\0' && end != text.c_str())
    return {true, first, false, 0, 0};
  return {};
}

inline NSAccessibilityRole appkit_role(int role) {
  switch (role) {
  case AH_AT_BUTTON:
    return NSAccessibilityButtonRole;
  case AH_AT_CHECKBOX:
  case AH_AT_SWITCH:
    return NSAccessibilityCheckBoxRole;
  case AH_AT_RADIO:
    return NSAccessibilityRadioButtonRole;
  case AH_AT_SLIDER:
    return NSAccessibilitySliderRole;
  case AH_AT_STEPPER:
    return NSAccessibilityIncrementorRole;
  case AH_AT_DROPDOWN:
    return NSAccessibilityPopUpButtonRole;
  case AH_AT_TEXT_INPUT:
    return NSAccessibilityTextFieldRole;
  case AH_AT_GROUP:
    return NSAccessibilityGroupRole;
  case AH_AT_IMAGE:
    return NSAccessibilityImageRole;
  case AH_AT_PROGRESS:
    return NSAccessibilityProgressIndicatorRole;
  case AH_AT_TAB_GROUP:
    // The segmented control is the thing carrying a Tab role, with its
    // segments as buttons inside it, so the group is what it is.
    return NSAccessibilityTabGroupRole;
  case AH_AT_LINK:
    return NSAccessibilityLinkRole;
  default:
    return NSAccessibilityStaticTextRole;
  }
}

inline void apply_words(AhAtElementObject *object, const Record &record) {
  NSAccessibilityRole role = appkit_role(record.role);
  // There is no switch role. A switch is a checkbox with the switch
  // subrole, which is what NSSwitch itself reports.
  NSAccessibilitySubrole subrole =
      record.role == AH_AT_SWITCH ? NSAccessibilitySwitchSubrole : nil;
  [object setAccessibilityRole:role];
  [object setAccessibilitySubrole:subrole];
  [object setAccessibilityRoleDescription:NSAccessibilityRoleDescription(
                                              role, subrole)];
  [object setAccessibilityHelp:ns(record.description)];
  [object setAccessibilityIdentifier:ns(record.identifier)];
  [object setAccessibilityMinValue:nil];
  [object setAccessibilityMaxValue:nil];
  [object setAccessibilityValueDescription:nil];

  if (record.role == AH_AT_TEXT) {
    // Static text carries its words as the value. A plain label has no
    // value of its own, so its name is the text and leaving it as a label
    // as well would have it read twice.
    const bool own_value = !record.value.empty();
    [object setAccessibilityLabel:own_value ? ns(record.name) : nil];
    [object setAccessibilityValue:ns(own_value ? record.value : record.name)];
    return;
  }
  [object setAccessibilityLabel:ns(record.name)];

  const bool toggle = record.role == AH_AT_CHECKBOX ||
                      record.role == AH_AT_RADIO ||
                      record.role == AH_AT_SWITCH;
  if (toggle && (record.value == "on" || record.value == "off")) {
    [object setAccessibilityValue:@(record.value == "on")];
    return;
  }
  if (record.role == AH_AT_SLIDER || record.role == AH_AT_PROGRESS) {
    if (const Numeric number = numeric(record.value); number.ok) {
      [object setAccessibilityValue:@(number.value)];
      [object setAccessibilityValueDescription:ns(record.value)];
      if (number.ranged) {
        [object setAccessibilityMinValue:@(number.low)];
        [object setAccessibilityMaxValue:@(number.high)];
      }
      return;
    }
  }
  [object setAccessibilityValue:ns(record.value)];
}

// What AppKit would have said about this view's subviews if nobody had
// set its children: an element speaks for itself, anything else speaks
// through its own children, and a hidden view says nothing.
inline NSArray *native_children(NSView *view) {
  NSMutableArray *native = [NSMutableArray array];
  for (NSView *subview in [view subviews]) {
    if ([subview isHidden])
      continue;
    if ([subview isAccessibilityElement])
      [native addObject:subview];
    else if (NSArray *derived = [subview accessibilityChildren])
      [native addObjectsFromArray:derived];
  }
  return native;
}

inline std::vector<void *> identities_of(NSArray *objects) {
  std::vector<void *> identities;
  for (id object in objects)
    identities.push_back((__bridge void *)object);
  return identities;
}

inline void release_records() {
#if !__has_feature(objc_arc)
  for (auto &[identity, record] : records()) {
    (void)identity;
    [record.object release];
  }
#endif
  records().clear();
  root_identities().clear();
  native_identities().clear();
}

inline bool same(const Record &a, const Record &b) {
  return a.parent == b.parent && a.children == b.children &&
         a.role == b.role && a.name == b.name && a.value == b.value &&
         a.description == b.description && a.identifier == b.identifier &&
         a.x == b.x && a.y == b.y && a.width == b.width &&
         a.height == b.height && a.enabled == b.enabled &&
         a.focused == b.focused && a.pressable == b.pressable &&
         a.adjustable == b.adjustable && a.focusable == b.focusable;
}

} // namespace ah_at_macos

extern "C" {

bool ah_at_sync(void *native_target, int target_kind,
                const AhAtElement *elements, int count,
                AhAtActionFn on_action, AhAtSyncStats *stats) {
  using namespace ah_at_macos;
  if (![NSThread isMainThread] || !on_action || count < 0)
    return false;
  action_fn() = on_action;

  NSView *view = nil;
  if (target_kind == AH_AT_VIEW) {
    id target = (__bridge id)native_target;
    if (![target isKindOfClass:[NSView class]])
      return false;
    view = target;
  } else {
    void *window_pointer = native_target;
#ifdef AFTER_HOURS_AT_DEFAULT_WINDOW
    // Sokol's implementation unit names its window getter here. Raylib
    // has no such unit, so its apps pass the window and this is absent.
    if (!window_pointer)
      window_pointer = (void *)AFTER_HOURS_AT_DEFAULT_WINDOW();
#endif
    id window = (__bridge id)window_pointer;
    if (![window isKindOfClass:[NSWindow class]])
      return false;
    view = [window contentView];
  }
  if (!view)
    return false;

  @autoreleasepool {
    AhAtSyncStats fresh;
    bool structure_changed = false;

    if (view != current_view()) {
      // One bridge, one view. The old one gets its native children back
      // rather than keeping a tree of elements for a canvas that isn't
      // there any more.
      if (current_view())
        [current_view()
            setAccessibilityChildren:native_children(current_view())];
      release_records();
      current_view() = view;
      structure_changed = true;
    }

    std::map<std::uint64_t, Record> incoming;
    std::vector<std::uint64_t> order;
    std::vector<std::uint64_t> roots;
    for (int i = 0; i < count; i++) {
      const AhAtElement &element = elements[i];
      if (!element.identity || incoming.contains(element.identity))
        return false;
      Record record;
      record.parent = element.parent;
      record.role = element.role;
      record.name = element.name ? element.name : "";
      record.value = element.value ? element.value : "";
      record.description = element.description ? element.description : "";
      record.identifier = element.identifier ? element.identifier : "";
      record.x = element.x;
      record.y = element.y;
      record.width = element.width;
      record.height = element.height;
      record.enabled = element.enabled;
      record.focused = element.focused;
      record.pressable = element.pressable;
      record.adjustable = element.adjustable;
      record.focusable = element.focusable;
      incoming[element.identity] = std::move(record);
      order.push_back(element.identity);
    }
    // A parent the flattening named but didn't send would leave an
    // element hanging off nothing.
    for (std::uint64_t identity : order) {
      const std::uint64_t parent = incoming[identity].parent;
      if (parent && !incoming.contains(parent))
        return false;
      if (parent)
        incoming[parent].children.push_back(identity);
      else
        roots.push_back(identity);
    }

    const std::uint64_t was_focused = [&] {
      for (const auto &[identity, record] : records())
        if (record.focused)
          return identity;
      return std::uint64_t{0};
    }();

    for (auto it = records().begin(); it != records().end();) {
      if (incoming.contains(it->first)) {
        ++it;
        continue;
      }
#if !__has_feature(objc_arc)
      [it->second.object release];
#endif
      it = records().erase(it);
      fresh.removed++;
      structure_changed = true;
    }

    // Objects first, so a parent and a child list can name things that
    // exist whatever order the diff touches them in.
    for (auto &[identity, record] : incoming) {
      if (auto known = records().find(identity); known != records().end()) {
        record.object = known->second.object;
        continue;
      }
      record.object = [[AhAtElementObject alloc] init];
      record.object.ahIdentity = identity;
      fresh.added++;
      structure_changed = true;
    }

    // Layout points, y down, into the view's own space. Sokol's content
    // view isn't flipped and a test's may be, so this asks rather than
    // assumes, the same way the native island adapter does. A child's
    // frame is then that rect less its parent's origin, which keeps the
    // flip in one place instead of once per level.
    const NSRect bounds = [view bounds];
    // A letterboxed canvas can keep every layout frame while the window
    // around it resizes, and the flip depends on the view's height, so
    // geometry is part of what the diff compares.
    const bool view_moved = !NSEqualRects(bounds, last_bounds()) ||
                            [view isFlipped] != last_flipped();
    last_bounds() = bounds;
    last_flipped() = [view isFlipped];
    const auto in_view = [&](const Record &record) {
      const CGFloat y = [view isFlipped]
                            ? bounds.origin.y + record.y
                            : bounds.origin.y + bounds.size.height -
                                  record.y - record.height;
      return NSMakeRect(bounds.origin.x + record.x, y, record.width,
                        record.height);
    };

    std::uint64_t now_focused = 0;
    for (auto &[identity, record] : incoming) {
      if (record.focused)
        now_focused = identity;
      const auto known = records().find(identity);
      const bool known_before = known != records().end();
      if (known_before && !view_moved && same(known->second, record))
        continue;
      if (known_before) {
        fresh.updated++;
        // A clock or a score changes its words often, and plain text
        // carries them as its name, so that's a value change rather than
        // a reason to have the whole screen re-read.
        const bool value_changed =
            known->second.value != record.value ||
            (record.role == AH_AT_TEXT && record.value.empty() &&
             known->second.name != record.name);
        if (value_changed)
          fresh.value_notifications++;
        if (known->second.parent != record.parent ||
            known->second.children != record.children ||
            known->second.role != record.role ||
            (record.role != AH_AT_TEXT && known->second.name != record.name))
          structure_changed = true;
      }

      AhAtElementObject *object = record.object;
      object.ahPressable = record.pressable;
      object.ahAdjustable = record.adjustable;
      object.ahFocusable = record.focusable;
      apply_words(object, record);
      // NSAccessibilityElement defaults to disabled, which would have
      // every control on the screen read as dimmed.
      [object setAccessibilityEnabled:record.enabled];
      [object ahSetFocusedFromSync:record.focused];

      NSRect frame = in_view(record);
      if (record.parent) {
        const NSRect parent = in_view(incoming[record.parent]);
        frame.origin.x -= parent.origin.x;
        frame.origin.y -= parent.origin.y;
        [object setAccessibilityParent:incoming[record.parent].object];
      } else {
        [object setAccessibilityParent:view];
      }
      [object setAccessibilityFrameInParentSpace:frame];

      NSMutableArray *children = [NSMutableArray array];
      for (std::uint64_t child : record.children)
        if (incoming.contains(child))
          [children addObject:incoming[child].object];
      [object setAccessibilityChildren:children];

      if (known_before &&
          (known->second.value != record.value ||
           (record.role == AH_AT_TEXT && record.value.empty() &&
            known->second.name != record.name)))
        NSAccessibilityPostNotification(
            object, NSAccessibilityValueChangedNotification);
    }

    NSArray *native = native_children(view);
    const std::vector<void *> native_now = identities_of(native);
    if (roots != root_identities() || native_now != native_identities()) {
      NSMutableArray *children = [NSMutableArray array];
      for (std::uint64_t root : roots)
        [children addObject:incoming[root].object];
      [children addObjectsFromArray:native];
      [view setAccessibilityChildren:children];
      root_identities() = roots;
      native_identities() = native_now;
      structure_changed = true;
    }

    records() = std::move(incoming);

    if (now_focused != was_focused) {
      fresh.focus_notifications++;
      id element = now_focused ? records()[now_focused].object : view;
      NSAccessibilityPostNotification(
          element, NSAccessibilityFocusedUIElementChangedNotification);
    }
    if (structure_changed) {
      fresh.layout_notifications++;
      NSAccessibilityPostNotification(view,
                                      NSAccessibilityLayoutChangedNotification);
    }
    if (stats)
      *stats = fresh;
  }
  return true;
}

void ah_at_detach() {
  using namespace ah_at_macos;
  @autoreleasepool {
    if (current_view())
      [current_view()
          setAccessibilityChildren:native_children(current_view())];
    current_view() = nil;
    release_records();
    action_fn() = nullptr;
  }
}

} // extern "C"

#endif // __APPLE__
