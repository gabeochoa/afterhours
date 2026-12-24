#pragma once

// AppKit adapter, one implementation unit per binary; objects outlive frames.

#if defined(__APPLE__)

#import <AppKit/AppKit.h>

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
- (void)ahSetFocusedFromSync:(BOOL)focused;
@end

@implementation AhAtElementObject

- (void)ahSetFocusedFromSync:(BOOL)focused {
  [super setAccessibilityFocused:focused];
}

// The base class throws on these instead of refusing.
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

// Focus is a request; clearing it has no library counterpart.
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
  bool operator==(const Record &) const = default;
};

struct State {
  std::map<std::uint64_t, Record> records;
  NSView *__unsafe_unretained view = nil; // borrowed from the app's window
  std::vector<std::uint64_t> roots;
  std::vector<void *> native;
  NSRect bounds = NSZeroRect;
  bool flipped = false;
};
inline State &state() {
  static State current;
  return current;
}

inline NSString *ns(const std::string &text) {
  return text.empty() ? nil
                      : [NSString stringWithUTF8String:text.c_str()];
}

struct Numeric {
  bool ok = false;
  double value = 0;
  bool ranged = false;
  double high = 0;
};
// "42%" / "3 of 5" become ranged numbers; other words stay strings.
inline Numeric numeric(const std::string &text) {
  double first = 0, second = 0;
  char tail = 0;
  // sscanf counts the number before failing the literal %, so check it first.
  if (!text.empty() && text.back() == '%' &&
      std::sscanf(text.c_str(), "%lf%%%c", &first, &tail) == 1)
    return {true, first, true, 100};
  if (std::sscanf(text.c_str(), "%lf of %lf%c", &first, &second, &tail) == 2)
    return {true, first, true, second};
  char *end = nullptr;
  first = std::strtod(text.c_str(), &end);
  if (end && *end == '\0' && end != text.c_str())
    return {true, first, false, 0};
  return {};
}

inline NSAccessibilityRole appkit_role(int role) {
  // Indexed by AhAtRole; a switch is a checkbox with a subrole (below).
  static const NSAccessibilityRole roles[] = {
      NSAccessibilityStaticTextRole, NSAccessibilityButtonRole,
      NSAccessibilityCheckBoxRole,   NSAccessibilityRadioButtonRole,
      NSAccessibilitySliderRole,     NSAccessibilityCheckBoxRole,
      NSAccessibilityIncrementorRole, NSAccessibilityPopUpButtonRole,
      NSAccessibilityTextFieldRole,  NSAccessibilityGroupRole,
      NSAccessibilityImageRole,      NSAccessibilityProgressIndicatorRole,
      NSAccessibilityTabGroupRole,   NSAccessibilityLinkRole};
  return role >= 0 && role < int(std::size(roles))
             ? roles[role]
             : NSAccessibilityStaticTextRole;
}

inline void apply_words(AhAtElementObject *object, const Record &record) {
  NSAccessibilityRole role = appkit_role(record.role);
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

  // Static text carries its words as the value, not also as a label.
  if (record.role == AH_AT_TEXT) {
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
        [object setAccessibilityMinValue:@0];
        [object setAccessibilityMaxValue:@(number.high)];
      }
      return;
    }
  }
  [object setAccessibilityValue:ns(record.value)];
}

// Setting children replaces derived subviews; clearing does not restore them.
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
  for (auto &[identity, record] : state().records) {
    (void)identity;
    [record.object release];
  }
#endif
  state().records.clear();
  state().roots.clear();
  state().native.clear();
}

} // namespace ah_at_macos

extern "C" {

bool ah_at_sync(void *native_target, int target_kind,
                const AhAtElement *elements, int count,
                AhAtActionFn on_action, AhAtSyncStats *stats) {
  using namespace ah_at_macos;
  State &st = state();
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

    if (view != st.view) {
      if (st.view)
        [st.view
            setAccessibilityChildren:native_children(st.view)];
      release_records();
      st.view = view;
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
      for (const auto &[identity, record] : st.records)
        if (record.focused)
          return identity;
      return std::uint64_t{0};
    }();

    for (auto it = st.records.begin(); it != st.records.end();) {
      if (incoming.contains(it->first)) {
        ++it;
        continue;
      }
#if !__has_feature(objc_arc)
      [it->second.object release];
#endif
      it = st.records.erase(it);
      fresh.removed++;
      structure_changed = true;
    }

    for (auto &[identity, record] : incoming) {
      if (auto known = st.records.find(identity); known != st.records.end()) {
        record.object = known->second.object;
        continue;
      }
      record.object = [[AhAtElementObject alloc] init];
      record.object.ahIdentity = identity;
      fresh.added++;
      structure_changed = true;
    }

    // Flip once at the view; children subtract the parent origin.
    const NSRect bounds = [view bounds];
    const bool view_moved = !NSEqualRects(bounds, st.bounds) ||
                            [view isFlipped] != st.flipped;
    st.bounds = bounds;
    st.flipped = [view isFlipped];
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
      const auto known = st.records.find(identity);
      const bool known_before = known != st.records.end();
      if (known_before && !view_moved && known->second == record)
        continue;
      // Plain text carries its words as its name, so new words are a value.
      const bool value_changed =
          known_before && (known->second.value != record.value ||
                           (record.role == AH_AT_TEXT && record.value.empty() &&
                            known->second.name != record.name));
      if (known_before) {
        fresh.updated++;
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
      // NSAccessibilityElement defaults to disabled.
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
        [children addObject:incoming[child].object];
      [object setAccessibilityChildren:children];

      if (value_changed)
        NSAccessibilityPostNotification(
            object, NSAccessibilityValueChangedNotification);
    }

    NSArray *native = native_children(view);
    const std::vector<void *> native_now = identities_of(native);
    if (roots != st.roots || native_now != st.native) {
      NSMutableArray *children = [NSMutableArray array];
      for (std::uint64_t root : roots)
        [children addObject:incoming[root].object];
      [children addObjectsFromArray:native];
      [view setAccessibilityChildren:children];
      st.roots = roots;
      st.native = native_now;
      structure_changed = true;
    }

    st.records = std::move(incoming);

    // Frame-only movement notifies nobody; AT reads frames on demand.
    if (now_focused != was_focused) {
      fresh.focus_notifications++;
      id element = now_focused ? st.records[now_focused].object : view;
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
    if (state().view)
      [state().view
          setAccessibilityChildren:native_children(state().view)];
    state().view = nil;
    release_records();
    action_fn() = nullptr;
  }
}

} // extern "C"

#endif // __APPLE__
