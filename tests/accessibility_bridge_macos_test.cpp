
// Real AppKit objects, no window: no VoiceOver cursor is proven here.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/accessibility_bridge.h>
#include <afterhours/src/plugins/ui/accessibility_bridge_macos.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace at = accessibility_bridge;

namespace {

ComponentConfig placed(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true);
}

struct Scene {
  bool muted = true;
  float volume = 0.42f;
  bool saved = false;
  bool extra = true;
  std::string heading = "Sound";
};

void build(ImmTestHarness &h, Scene &scene) {
  auto &ctx = h.context();
  auto panel = div(ctx, mk(h.root(), 0),
                   placed(40, 30, 400, 400)
                       .with_debug_name("panel")
                       .with_accessible(AccessibleRole::Group, "Settings"));
  scene.saved = button(ctx, mk(panel.ent(), 0),
                       placed(20, 10, 120, 40)
                           .with_label("Save")
                           .with_tooltip("Save the document")
                           .with_accessible_name("Save document")
                           .with_debug_name("save"));
  label(ctx, mk(panel.ent(), 1), scene.heading,
        placed(20, 60, 160, 24).with_debug_name("heading"));
  checkbox(ctx, mk(panel.ent(), 2), scene.muted,
           placed(20, 100, 200, 44).with_label("Mute").with_debug_name("cb"));
  slider(ctx, mk(panel.ent(), 3), scene.volume,
         placed(20, 160, 220, 30)
             .with_label("Volume")
             .with_debug_name("sl"));
  progress_bar(ctx, mk(panel.ent(), 4), 0.75f,
               placed(20, 210, 220, 20)
                   .with_label("Loading")
                   .with_debug_name("pb"));
  button(ctx, mk(panel.ent(), 5),
         placed(20, 250, 120, 40)
             .with_label("Delete")
             .with_disabled(true)
             .with_debug_name("del"));
  if (scene.extra)
    button(ctx, mk(panel.ent(), 6),
           placed(20, 310, 120, 40).with_label("Extra").with_debug_name("x"));
  h.layout_only();
}

id find_object(NSArray *objects, NSString *identifier) {
  for (id object in objects) {
    if ([[object accessibilityIdentifier] isEqualToString:identifier])
      return object;
    if (id found = find_object([object accessibilityChildren], identifier))
      return found;
  }
  return nil;
}
id find_object(NSView *view, NSString *identifier) {
  return find_object([view accessibilityChildren], identifier);
}

bool close_to(CGFloat a, CGFloat b) { return std::fabs(a - b) < 0.5; }
bool frame_is(id object, CGFloat x, CGFloat y, CGFloat w, CGFloat h) {
  const NSRect frame = [object accessibilityFrameInParentSpace];
  return close_to(frame.origin.x, x) && close_to(frame.origin.y, y) &&
         close_to(frame.size.width, w) && close_to(frame.size.height, h);
}

} // namespace

TEST(a_drawn_screen_becomes_appkit_elements) {
  @autoreleasepool {
    at::detach();
    ImmTestHarness h;
    Scene scene;
    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 800, 600)];
    NSButton *native = [NSButton buttonWithTitle:@"Native" target:nil
                                          action:nil];
    [native setFrame:NSMakeRect(600, 500, 90, 32)];
    [view addSubview:native];
    CHECK([[view accessibilityChildren] count] == 1);

    build(h, scene);
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK(at::last_sync().added == 8);
    CHECK(at::last_sync().layout_notifications == 1);

    id panel = find_object(view, @"panel");
    id save = find_object(view, @"save");
    id heading = find_object(view, @"heading");
    id mute = find_object(view, @"cb");
    id volume = find_object(view, @"sl");
    id loading = find_object(view, @"pb");
    id remove = find_object(view, @"del");
    CHECK(panel && save && heading && mute && volume && loading && remove);
    if (!panel || !save || !volume)
      return;

    CHECK([[panel accessibilityRole] isEqualToString:NSAccessibilityGroupRole]);
    CHECK([[panel accessibilityLabel] isEqualToString:@"Settings"]);
    CHECK([[panel accessibilityChildren] count] == 7);
    CHECK([panel accessibilityParent] == view);
    CHECK(frame_is(panel, 40, 170, 400, 400));

    CHECK([[save accessibilityRole] isEqualToString:NSAccessibilityButtonRole]);
    CHECK([[save accessibilityLabel] isEqualToString:@"Save document"]);
    CHECK([[save accessibilityHelp] isEqualToString:@"Save the document"]);
    CHECK([save isAccessibilityEnabled]);
    CHECK([save accessibilityParent] == panel);
    CHECK(frame_is(save, 20, 350, 120, 40));
    CHECK(close_to([save accessibilityFrame].origin.x, 60));
    CHECK(close_to([save accessibilityFrame].origin.y, 520));

    CHECK([[heading accessibilityRole]
        isEqualToString:NSAccessibilityStaticTextRole]);
    CHECK([[heading accessibilityValue] isEqualToString:@"Sound"]);
    CHECK([heading accessibilityLabel] == nil);

    CHECK([[mute accessibilityRole] isEqualToString:NSAccessibilityCheckBoxRole]);
    CHECK([[mute accessibilityValue] isKindOfClass:[NSNumber class]]);
    CHECK([[mute accessibilityValue] boolValue]);

    CHECK([[volume accessibilityRole] isEqualToString:NSAccessibilitySliderRole]);
    CHECK(close_to([[volume accessibilityValue] doubleValue], 42));
    CHECK(close_to([[volume accessibilityMinValue] doubleValue], 0));
    CHECK(close_to([[volume accessibilityMaxValue] doubleValue], 100));
    CHECK([[volume accessibilityValueDescription] isEqualToString:@"42%"]);
    CHECK([[loading accessibilityRole]
        isEqualToString:NSAccessibilityProgressIndicatorRole]);
    CHECK(close_to([[loading accessibilityValue] doubleValue], 75));

    CHECK(![remove isAccessibilityEnabled]);

    NSArray *children = [view accessibilityChildren];
    CHECK([children count] == 2);
    CHECK([children firstObject] == panel);
    CHECK([[[children lastObject] accessibilityRole]
        isEqualToString:NSAccessibilityButtonRole]);

    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    const AhAtSyncStats quiet = at::last_sync();
    CHECK(quiet.added == 0 && quiet.removed == 0 && quiet.updated == 0);
    CHECK(quiet.value_notifications == 0 && quiet.focus_notifications == 0);
    CHECK(quiet.layout_notifications == 0);
    CHECK(find_object(view, @"save") == save);

    h.begin_frame();
    build(h, scene);
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK(at::last_sync().added == 0 && at::last_sync().removed == 0);
    CHECK(at::last_sync().layout_notifications == 0);
    CHECK(find_object(view, @"save") == save);
    CHECK(find_object(view, @"sl") == volume);

    at::publish(h.context(), {.offset_x = 0.f, .offset_y = -12.f, .scale = 1.f});
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK(at::last_sync().updated == 8);
    CHECK(at::last_sync().layout_notifications == 0);
    CHECK(at::last_sync().value_notifications == 0);
    CHECK(frame_is(save, 20, 350, 120, 40)); // its parent moved with it
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));

    scene.volume = 0.5f;
    h.begin_frame();
    build(h, scene);
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK(at::last_sync().value_notifications == 1);
    CHECK(at::last_sync().layout_notifications == 0);
    CHECK(close_to([[volume accessibilityValue] doubleValue], 50));
    CHECK(find_object(view, @"sl") == volume);

    scene.heading = "Sound and music";
    h.begin_frame();
    build(h, scene);
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK(at::last_sync().value_notifications == 1);
    CHECK(at::last_sync().layout_notifications == 0);
    CHECK([[heading accessibilityValue] isEqualToString:@"Sound and music"]);

    CHECK(![heading accessibilityPerformPress]);
    CHECK(![remove accessibilityPerformPress]);
    CHECK(![volume accessibilityPerformPress]);
    CHECK(![save accessibilityPerformIncrement]);

    CHECK([volume accessibilityPerformIncrement]);
    at::publish(h.context());
    h.begin_frame();
    build(h, scene);
    CHECK_APPROX(scene.volume, 0.51f);

    CHECK([save accessibilityPerformPress]);
    at::publish(h.context());
    h.begin_frame();
    build(h, scene);
    CHECK(scene.saved);
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK([save isAccessibilityFocused]);

    [mute setAccessibilityFocused:YES];
    CHECK(![mute isAccessibilityFocused]);
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK(at::last_sync().focus_notifications == 1);
    CHECK([mute isAccessibilityFocused]);
    CHECK(![save isAccessibilityFocused]);

    scene.extra = false;
    h.begin_frame();
    build(h, scene);
    at::publish(h.context());
    CHECK(at::apply_to_view((__bridge void *)view));
    CHECK(at::last_sync().removed == 1);
    CHECK(at::last_sync().layout_notifications == 1);
    CHECK(find_object(view, @"x") == nil);
    CHECK([[panel accessibilityChildren] count] == 6);

    CHECK(!at::apply_to_view((__bridge void *)@"not a view"));
    CHECK(!at::apply());

    at::detach();
    CHECK([[view accessibilityChildren] count] == 1);
    CHECK(find_object(view, @"panel") == nil);
  }
}

TEST(the_rest_of_the_roles_land_where_appkit_expects_them) {
  @autoreleasepool {
    at::detach();
    ImmTestHarness h;
    auto &ctx = h.context();
    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 800, 600)];

    bool wifi = true;
    toggle_switch(ctx, mk(h.root(), 0), wifi,
                  placed(0, 0, 200, 44).with_label("Wi-Fi").with_debug_name("tg"));
    std::vector<std::string> sizes{"Low", "Medium", "High"};
    size_t size = 1;
    const auto build_stepper = [&] {
      stepper(ctx, mk(h.root(), 1), sizes, size,
              placed(0, 60, 300, 50)
                  .with_font(UIComponent::DEFAULT_FONT, pixels(18))
                  .with_debug_name("st"));
    };
    build_stepper();
    std::vector<std::string> colours{"Red", "Green"};
    size_t colour = 1;
    dropdown(ctx, mk(h.root(), 2), colours, colour,
             placed(0, 130, 240, 44).with_label("Colour").with_debug_name("dd"));
    std::vector<std::string> ranges{"Day", "Week"};
    size_t range = 1;
    segmented_control(ctx, mk(h.root(), 3), ranges, range,
                      placed(0, 200, 300, 40)
                          .with_label("Range")
                          .with_debug_name("seg"));
    int stars = 3;
    rating(ctx, mk(h.root(), 4), stars, 5,
           placed(0, 260, 220, 40).with_label("Stars").with_debug_name("rating"));
    size_t chosen = 0;
    radio_group(ctx, mk(h.root(), 5),
                std::array<std::string_view, 2>{"Small", "Large"}, chosen,
                placed(0, 320, 240, 40).with_debug_name("radio"));
    h.layout_only();
    at::publish(ctx);
    CHECK(at::apply_to_view((__bridge void *)view));

    id toggle = find_object(view, @"tg");
    CHECK([[toggle accessibilityRole] isEqualToString:NSAccessibilityCheckBoxRole]);
    CHECK([[toggle accessibilitySubrole] isEqualToString:NSAccessibilitySwitchSubrole]);
    CHECK([[toggle accessibilityValue] boolValue]);

    id step = find_object(view, @"st");
    CHECK([[step accessibilityRole] isEqualToString:NSAccessibilityIncrementorRole]);
    CHECK([[step accessibilityValue] isEqualToString:@"Medium"]);
    CHECK([step accessibilityPerformIncrement]);
    at::publish(ctx);
    h.begin_frame();
    build_stepper();
    CHECK(size == 2);

    id drop = find_object(view, @"dd");
    CHECK([[drop accessibilityRole] isEqualToString:NSAccessibilityPopUpButtonRole]);
    CHECK([[drop accessibilityValue] isEqualToString:@"Green"]);
    id seg = find_object(view, @"seg");
    CHECK([[seg accessibilityRole] isEqualToString:NSAccessibilityTabGroupRole]);
    CHECK([[seg accessibilityChildren] count] == 2);
    id star = find_object(view, @"rating");
    CHECK([[star accessibilityRole] isEqualToString:NSAccessibilitySliderRole]);
    CHECK(close_to([[star accessibilityValue] doubleValue], 3));
    CHECK(close_to([[star accessibilityMaxValue] doubleValue], 5));
    CHECK([[star accessibilityValueDescription] isEqualToString:@"3 of 5"]);
    id small = find_object(view, @"radio_0");
    CHECK([[small accessibilityRole] isEqualToString:NSAccessibilityRadioButtonRole]);
    CHECK([[small accessibilityLabel] isEqualToString:@"Small"]);
    CHECK([[small accessibilityValue] boolValue]);
    at::detach();
  }
}

int main() {
  return ui_test::run_registered_tests("accessibility_bridge_macos");
}
