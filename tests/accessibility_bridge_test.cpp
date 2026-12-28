// accessibility_bridge_test.cpp
// What a screen reader gets from a drawn screen: one element per widget
// rather than one per entity, frames cut to what's on screen, a modal
// that takes the page behind it out of the tree, and presses that reach
// the widget on the build that reads them. No platform here -- the macOS
// objects have their own test, and this tree is what UIA or AT-SPI would
// read too.

#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/accessibility_bridge.h>
#include <afterhours/src/plugins/ui/text_input/component.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace at = accessibility_bridge;

namespace {

// The harness clears the UI between cases; the bridge's snapshot is
// process-wide, so it comes along too.
struct Harness : ImmTestHarness {
  Harness() { at::detach(); }
  ~Harness() { at::detach(); }
};

int count_named(const std::vector<at::Element> &elements,
                const std::string &name) {
  int total = 0;
  for (const at::Element &element : elements)
    total += (element.name == name) + count_named(element.children, name);
  return total;
}
int count_named(const std::string &name) {
  return count_named(at::tree(), name);
}

EntityID entity_named(ImmTestHarness &h, const std::string &debug) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == debug)
      return e->id;
  return -1;
}

ComponentConfig placed(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true);
}

struct Page {
  bool muted = true;
  bool wifi = false;
  float volume = 0.42f;
  bool saved = false;
};

// Built through one function so a second frame reuses the same entities,
// the way an app's screen does. `saved` is what button() returned on the
// most recent build.
void build_page(Harness &h, Page &page) {
  auto &ctx = h.context();
  auto panel =
      div(ctx, mk(h.root(), 0),
          placed(40, 30, 400, 500)
              .with_debug_name("panel")
              .with_accessible(AccessibleRole::Group, "Settings")
              .with_flex_direction(FlexDirection::Column));
  label(ctx, mk(panel.ent(), 0), "Sound",
        ComponentConfig{}.with_debug_name("heading"));
  page.saved = button(ctx, mk(panel.ent(), 1),
                      ComponentConfig{}
                          .with_label("Save")
                          .with_tooltip("Save the document")
                          .with_accessible_name("Save document")
                          .with_debug_name("save"));
  checkbox(ctx, mk(panel.ent(), 2), page.muted,
           ComponentConfig{}.with_label("Mute").with_debug_name("cb"));
  toggle_switch(ctx, mk(panel.ent(), 3), page.wifi,
                ComponentConfig{}.with_label("Wi-Fi").with_debug_name("tg"));
  slider(ctx, mk(panel.ent(), 4), page.volume,
         ComponentConfig{}
             .with_label("Volume")
             .with_size(ComponentSize{pixels(200), pixels(30)})
             .with_debug_name("sl"));
  progress_bar(ctx, mk(panel.ent(), 5), 0.75f,
               ComponentConfig{}
                   .with_label("Loading")
                   .with_size(ComponentSize{pixels(200), pixels(20)})
                   .with_debug_name("pb"));
  button(ctx, mk(panel.ent(), 6),
         ComponentConfig{}
             .with_label("Delete")
             .with_disabled(true)
             .with_debug_name("del"));
  h.layout_only();
}

// HandleClicks as a real frame runs it, because the press timing below is
// only meaningful against the system that clears `down`.
void run_clicks(ImmTestHarness &h) {
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &h.context();
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
}

} // namespace

TEST(a_widget_is_one_element_however_many_entities_it_took) {
  Harness h;
  Page page;
  build_page(h, page);
  at::publish(h.context());

  const at::Element *panel = at::find_by_identifier("panel");
  CHECK(panel != nullptr);
  if (!panel)
    return;
  CHECK(panel->role == AccessibleRole::Group);
  CHECK(panel->name == "Settings");
  CHECK(panel->children.size() == 7);
  // The heading is ordinary text, and it's there: a page of controls with
  // nothing saying what they're for isn't an accessible page.
  CHECK(panel->children[0].role == AccessibleRole::Text);
  CHECK(panel->children[0].name == "Sound");
  CHECK(!panel->children[0].pressable);
  CHECK(!panel->children[0].focusable);

  const at::Element *save = at::find_by_identifier("save");
  CHECK(save && save->role == AccessibleRole::Button);
  CHECK(save && save->name == "Save document");
  CHECK(save && save->description == "Save the document");
  CHECK(save && save->pressable && save->focusable && save->enabled);

  // Row, label and indicator in the entity tree; one checkbox here.
  CHECK(count_named("Mute") == 1);
  const at::Element *mute = at::find_by_identifier("cb");
  CHECK(mute && mute->role == AccessibleRole::Checkbox);
  CHECK(mute && mute->value == "on");
  CHECK(mute && mute->children.empty());
  CHECK(mute && mute->pressable);

  CHECK(count_named("Wi-Fi") == 1);
  const at::Element *wifi = at::find_by_identifier("tg");
  CHECK(wifi && wifi->role == AccessibleRole::Switch && wifi->value == "off");

  CHECK(count_named("Volume") == 1);
  const at::Element *volume = at::find_by_identifier("sl");
  CHECK(volume && volume->role == AccessibleRole::Slider);
  CHECK(volume && volume->value == "42%");
  // A slider is dragged or arrowed. There's no press to offer, and
  // offering one that did nothing would be worse.
  CHECK(volume && volume->adjustable && !volume->pressable);
  CHECK(volume && volume->focusable);

  // The bar's own "Loading: 75%" label doesn't say it a second time.
  CHECK(count_named("Loading: 75%") == 0);
  const at::Element *loading = at::find_by_identifier("pb");
  CHECK(loading && loading->role == AccessibleRole::ProgressBar);
  CHECK(loading && loading->value == "75%");
  CHECK(loading && !loading->pressable && !loading->adjustable);

  const at::Element *remove = at::find_by_identifier("del");
  CHECK(remove && !remove->enabled);
  CHECK(remove && !remove->pressable && !remove->focusable);
  CHECK(remove && !at::perform(remove->identity, at::Action::Press));

  // Frames are where layout put the widgets, inside the panel at 40,30.
  CHECK(panel->frame.x == 40.f && panel->frame.y == 30.f);
  CHECK(save && save->frame.x == 40.f && save->frame.y > 30.f);
  CHECK(save && save->frame.width > 0.f && save->frame.height > 0.f);
  CHECK(at::element_count() == 8);
}

TEST(layout_and_decoration_arent_elements) {
  Harness h;
  auto &ctx = h.context();
  auto unnamed = div(ctx, mk(h.root(), 0),
                     placed(0, 0, 300, 200)
                         .with_accessible_role(AccessibleRole::Group)
                         .with_debug_name("unnamed_group"));
  button(ctx, mk(unnamed.ent(), 0),
         ComponentConfig{}.with_label("Promoted").with_debug_name("inside"));
  image(ctx, mk(h.root(), 1),
        placed(320, 0, 60, 60).with_debug_name("decoration"));
  image(ctx, mk(h.root(), 2),
        placed(400, 0, 60, 60)
            .with_accessible(AccessibleRole::Image, "Cover art")
            .with_debug_name("cover"));
  // An icon button nobody named still has to be reachable.
  button(ctx, mk(h.root(), 3),
         placed(0, 220, 40, 40).with_label(" ").with_debug_name("icon"));
  h.layout_only();
  at::publish(ctx);

  CHECK(at::find_by_identifier("unnamed_group") == nullptr);
  CHECK(at::find_by_identifier("inside") != nullptr);
  CHECK(at::tree().front().identifier == "inside");
  CHECK(at::find_by_identifier("decoration") == nullptr);
  const at::Element *cover = at::find_by_name("Cover art");
  CHECK(cover && cover->role == AccessibleRole::Image);
  const at::Element *icon = at::find_by_identifier("icon");
  CHECK(icon && icon->role == AccessibleRole::Button && icon->pressable);
  CHECK(icon && icon->name.empty());
}

TEST(hidden_inert_and_clipped_things_leave_the_tree) {
  Harness h;
  auto &ctx = h.context();
  auto hidden = div(ctx, mk(h.root(), 0),
                    placed(0, 0, 200, 100).with_hidden(true));
  button(ctx, mk(hidden.ent(), 0),
         ComponentConfig{}.with_label("Hidden child").with_debug_name("hc"));
  auto inert = div(ctx, mk(h.root(), 1), placed(0, 110, 200, 100).with_inert());
  button(ctx, mk(inert.ent(), 0),
         ComponentConfig{}.with_label("Inert child").with_debug_name("ic"));

  // A viewport 100 tall at y=250, with one row half out of it and one row
  // clear of it altogether.
  auto viewport = div(ctx, mk(h.root(), 2),
                      placed(0, 250, 200, 100).with_overflow(Overflow::Hidden));
  button(ctx, mk(viewport.ent(), 0),
         placed(0, 80, 120, 40).with_label("Half").with_debug_name("half"));
  button(ctx, mk(viewport.ent(), 1),
         placed(0, 160, 120, 40).with_label("Gone").with_debug_name("gone"));
  // Off the screen entirely, no clip involved.
  button(ctx, mk(h.root(), 3),
         placed(0, 700, 120, 40).with_label("Below").with_debug_name("below"));
  h.layout_only();
  at::publish(ctx);

  CHECK(at::find_by_identifier("hc") == nullptr);
  CHECK(at::find_by_identifier("ic") == nullptr);
  CHECK(at::find_by_identifier("gone") == nullptr);
  CHECK(at::find_by_identifier("below") == nullptr);
  const at::Element *half = at::find_by_identifier("half");
  CHECK(half != nullptr);
  if (half) {
    // 250 + 80, cut where the viewport ends at 350. The cursor lands on
    // the part of the row somebody could actually look at.
    CHECK(half->frame.y == 330.f);
    CHECK(half->frame.height == 20.f);
  }
  CHECK(at::element_count() == 1);
}

TEST(a_modal_gate_keeps_the_dialog_and_drops_the_page) {
  Harness h;
  auto &ctx = h.context();
  button(ctx, mk(h.root(), 0),
         placed(0, 0, 120, 40).with_label("Behind").with_debug_name("behind"));
  auto dialog = div(ctx, mk(h.root(), 1),
                    placed(200, 150, 300, 200)
                        .with_accessible(AccessibleRole::Group, "Confirm")
                        .with_debug_name("dialog"));
  button(ctx, mk(dialog.ent(), 0),
         ComponentConfig{}.with_label("Confirm it").with_debug_name("ok"));
  h.layout_only();

  // The shape modal.h installs: only the dialog's own tree takes input.
  const EntityID dialog_id = dialog.ent().id;
  ctx.add_input_gate("modal", [dialog_id](EntityID id) {
    EntityID at_id = id;
    for (int depth = 0; depth < 64 && at_id >= 0; depth++) {
      if (at_id == dialog_id)
        return true;
      const OptEntity entity = UICollectionHolder::getEntityForID(at_id);
      if (!entity.valid() || !entity.asE().has<UIComponent>())
        return false;
      at_id = entity.asE().get<UIComponent>().parent;
    }
    return false;
  });
  at::publish(ctx);

  // The root is gated and the dialog is inside it, which is why a gate
  // drops an element rather than its subtree.
  CHECK(at::find_by_identifier("behind") == nullptr);
  CHECK(at::find_by_identifier("dialog") != nullptr);
  CHECK(at::find_by_identifier("ok") != nullptr);
  CHECK(at::element_count() == 2);
}

// An action queued against an old tree doesn't get to press a widget a
// modal has since covered, because the drain asks the guards again.
TEST(an_action_that_lost_its_widget_is_dropped) {
  Harness h;
  Page page;
  build_page(h, page);
  at::publish(h.context());
  const at::Element *save = at::find_by_identifier("save");
  CHECK(save && at::perform(save->identity, at::Action::Press));
  h.context().add_input_gate("modal", [](EntityID) { return false; });
  at::publish(h.context());
  CHECK(at::pending_actions() == 0);
  h.context().remove_input_gate("modal");
  h.begin_frame();
  build_page(h, page);
  CHECK(!page.saved);
}

TEST(a_press_reaches_the_build_that_reads_it) {
  Harness h;
  Page page;
  build_page(h, page);
  run_clicks(h);
  at::publish(h.context());
  const at::Element *save = at::find_by_identifier("save");
  frame_loop::consume_frame_request();
  CHECK(save && at::perform(save->identity, at::Action::Press));
  CHECK(at::pending_actions() == 1);
  // An idle on-demand app has to be woken, or the press waits for a frame
  // somebody else asked for.
  CHECK(frame_loop::frame_requested());

  // The frame the event arrived for. Its build is already too late to see
  // the press, and HandleClicks would have cleared one replayed at event
  // time; the drain in publish() runs after both.
  h.begin_frame();
  build_page(h, page);
  CHECK(!page.saved);
  run_clicks(h);
  at::publish(h.context());
  CHECK(h.context().focus_id == entity_named(h, "save"));

  h.begin_frame();
  build_page(h, page);
  CHECK(page.saved);
  run_clicks(h);
  at::publish(h.context());

  // And it fires once.
  h.begin_frame();
  build_page(h, page);
  CHECK(!page.saved);
}

TEST(pressing_a_checkbox_row_toggles_it_through_its_indicator) {
  Harness h;
  Page page;
  build_page(h, page);
  at::publish(h.context());
  const at::Element *mute = at::find_by_identifier("cb");
  CHECK(mute && at::perform(mute->identity, at::Action::Press));
  at::publish(h.context());
  h.begin_frame();
  build_page(h, page);
  CHECK(!page.muted);
  at::publish(h.context());
  const at::Element *again = at::find_by_identifier("cb");
  CHECK(again && again->value == "off");
  // Focus went to the indicator, which is the tab stop, and the tree
  // reports it on the row.
  CHECK(again && again->focused);
}

TEST(adjusting_a_slider_steps_it_the_way_an_arrow_does) {
  Harness h;
  Page page;
  build_page(h, page);
  at::publish(h.context());
  const at::Element *volume = at::find_by_identifier("sl");
  CHECK(volume && !at::perform(volume->identity, at::Action::Press));
  CHECK(volume && at::perform(volume->identity, at::Action::Increment));
  CHECK(volume && at::perform(volume->identity, at::Action::Increment));
  CHECK(volume && at::perform(volume->identity, at::Action::Decrement));
  at::publish(h.context());
  h.begin_frame();
  build_page(h, page);
  // Three queued steps, one of them back: the arrow's own 1% each.
  CHECK_APPROX(page.volume, 0.43f);
  at::publish(h.context());
  const at::Element *again = at::find_by_identifier("sl");
  CHECK(again && again->value == "43%");
}

TEST(focus_on_a_part_is_reported_on_its_widget) {
  Harness h;
  Page page;
  build_page(h, page);
  h.context().set_focus(entity_named(h, "slider_background"));
  at::publish(h.context());
  const at::Element *volume = at::find_by_identifier("sl");
  CHECK(volume && volume->focused);
  CHECK(!at::find_by_identifier("save")->focused);
}

TEST(a_tray_reports_and_takes_focus_through_its_selection) {
  Harness h;
  auto &ctx = h.context();
  std::vector<std::string> labels{"Day", "Week", "Month"};
  size_t selected = 1;
  auto seg = segmented_control(ctx, mk(h.root(), 0), labels, selected,
                               ComponentConfig{}
                                   .with_label("Range")
                                   .with_debug_name("seg"));
  h.layout_only();
  // What HandleTrayNavigation rebuilds each frame; layout_only doesn't run
  // the post-layout systems, so the list is filled the way it does.
  HasTray &tray = seg.ent().get<HasTray>();
  tray.navigable_children = seg.ent().get<UIComponent>().children;
  tray.selection_index = 1;
  ctx.set_focus(seg.ent().id);
  at::publish(ctx);

  const at::Element *range = at::find_by_identifier("seg");
  CHECK(range && range->role == AccessibleRole::Tab);
  CHECK(range && range->value == "Week");
  CHECK(range && range->children.size() == 3);
  // The tray itself isn't pressable -- its listener only forwards from a
  // system that's already run -- and its segments are.
  CHECK(range && !range->pressable);
  CHECK(range && range->children[1].name == "Week");
  CHECK(range && range->children[1].focused);
  CHECK(range && !range->children[0].focused);

  // Focusing a segment selects it and leaves keyboard focus on the tray,
  // where the arrow keys can still drive it.
  CHECK(range && at::perform(range->children[2].identity, at::Action::Focus));
  at::publish(ctx);
  CHECK(tray.selection_index == 2);
  CHECK(ctx.focus_id == seg.ent().id);
  const at::Element *again = at::find_by_identifier("seg");
  CHECK(again && again->children[2].focused);
}

TEST(an_open_dropdown_keeps_its_options) {
  Harness h;
  auto &ctx = h.context();
  std::vector<std::string> colours{"Red", "Green", "Blue"};
  size_t index = 1;
  const auto build = [&] {
    return dropdown(ctx, mk(h.root(), 0), colours, index,
                    ComponentConfig{}
                        .with_label("Colour")
                        .with_size({pixels(240), pixels(44)})
                        .with_debug_name("dd"));
  };
  auto drop = build();
  h.layout_only();
  at::publish(ctx);
  const at::Element *closed = at::find_by_identifier("dd");
  CHECK(closed && closed->role == AccessibleRole::Dropdown);
  CHECK(closed && closed->value == "Green");
  // Its label and its trigger are parts, so a closed dropdown is one
  // element and pressing it opens it.
  CHECK(closed && closed->children.empty());
  CHECK(closed && closed->pressable);
  CHECK(count_named("Colour") == 1);

  drop.ent().get<HasDropdownState>().on = true;
  h.begin_frame();
  build();
  h.layout_only();
  at::publish(ctx);
  const at::Element *open = at::find_by_identifier("dd");
  CHECK(open && open->children.size() == 3);
  if (open && open->children.size() == 3) {
    CHECK(open->children[0].name == "Red");
    CHECK(open->children[2].name == "Blue");
    CHECK(open->children[0].pressable);
  }
}

TEST(radios_say_their_names_and_which_one_is_on) {
  Harness h;
  auto &ctx = h.context();
  size_t selected = 1;
  radio_group(ctx, mk(h.root(), 0),
              std::array<std::string_view, 2>{"Small", "Large"}, selected,
              ComponentConfig{}
                  .with_label("Size")
                  .with_size({pixels(240), pixels(40)})
                  .with_debug_name("radio"));
  h.layout_only();
  at::publish(ctx);

  const at::Element *group = at::find_by_identifier("radio");
  CHECK(group && group->role == AccessibleRole::Group);
  CHECK(group && group->name == "Size");
  CHECK(group && group->children.size() == 2);
  if (group && group->children.size() == 2) {
    CHECK(group->children[0].role == AccessibleRole::Radio);
    CHECK(group->children[0].name == "Small");
    CHECK(group->children[0].value == "off");
    CHECK(group->children[1].value == "on");
    CHECK(group->children[0].pressable);
  }
  CHECK(count_named("Small") == 1); // not again from its label child
}

TEST(a_text_field_says_what_is_on_screen_and_takes_focus) {
  Harness h;
  auto &ctx = h.context();
  std::string secret = "hunter2";
  std::string name;
  imm::text_input(ctx, mk(h.root(), 0), secret,
             ComponentConfig{}
                 .with_label("Password")
                 .with_mask_char('*')
                 .with_size({pixels(320), pixels(40)})
                 .with_debug_name("password"));
  imm::text_input(ctx, mk(h.root(), 1), name,
             ComponentConfig{}
                 .with_label("Name")
                 .with_placeholder("Ada")
                 .with_size({pixels(320), pixels(40)})
                 .with_debug_name("name_field"));
  h.layout_only();
  at::publish(ctx);

  const at::Element *password = at::find_by_identifier("password");
  CHECK(password && password->role == AccessibleRole::TextInput);
  CHECK(password && password->name == "Password");
  CHECK(password && password->value == "*******");
  // No press: the field's click listener positions the caret from the
  // pointer, and there's no pointer in this story.
  CHECK(password && !password->pressable && password->focusable);
  const at::Element *field = at::find_by_identifier("name_field");
  CHECK(field && field->name == "Name");
  CHECK(field && field->value.empty()); // a placeholder isn't typed text

  CHECK(password && at::perform(password->identity, at::Action::Focus));
  at::publish(ctx);
  CHECK(ctx.focus_id == entity_named(h, "text_input_field"));
  const at::Element *again = at::find_by_identifier("password");
  CHECK(again && again->focused);
}

TEST(identity_survives_a_rebuild_and_a_letterbox_moves_frames) {
  Harness h;
  Page page;
  build_page(h, page);
  at::publish(h.context());
  const std::uint64_t save = at::find_by_identifier("save")->identity;
  const std::uint64_t mute = at::find_by_identifier("cb")->identity;
  CHECK(save != 0 && save != mute);

  h.begin_frame();
  build_page(h, page);
  at::publish(h.context(), {.offset_x = 100.f, .offset_y = 50.f, .scale = 2.f});
  const at::Element *again = at::find_by_identifier("save");
  CHECK(again && again->identity == save);
  CHECK(at::find_by_identifier("cb")->identity == mute);
  // 40 across, doubled, plus the bar the letterbox left on the left.
  CHECK(again && again->frame.x == 180.f);
  CHECK(again && again->frame.width > 0.f);
  const at::Element *panel = at::find_by_identifier("panel");
  CHECK(panel && panel->frame.y == 110.f);
  CHECK(panel && panel->frame.width == 800.f);
}

// No adapter macro in this test, and saying so beats pretending a
// platform heard about any of this.
TEST(applying_without_an_adapter_is_false) {
  Harness h;
  Page page;
  build_page(h, page);
  at::publish(h.context());
  CHECK(!at::apply());
  CHECK(!at::apply_to_view(nullptr));
  CHECK(at::element_count() == 8);
}

TEST(the_system_publishes_without_a_platform) {
  Harness h;
  Page page;
  build_page(h, page);
  PublishAccessibilityBridge<ui_test::TestInputAction> system;
  system.for_each_with(h.root(), h.context(), 0.f);
  CHECK(at::element_count() == 8);
}

int main() { return ui_test::run_registered_tests("accessibility_bridge"); }
