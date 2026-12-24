// ui_pass_skip_test.cpp
// The optional UI passes skip a screen that doesn't use them, and a screen
// that starts using one mid-run gets it in that same frame.
//
// Everything here goes through ui::setup_with_resolution() and
// SystemManager::run(), because the thing under test is which passes the
// bridge decides to run. Calling a system directly would bypass the gate
// and prove nothing. Counts are asserted, timings aren't: a timing
// threshold on a loaded CI box is a flake with extra steps.
//
// The mouse and the last action are scripted from inside the build system,
// which runs after BeginUIContextManager has read the real backend and
// before the post-build bridge runs. That's the same place a game's own
// input lands.

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/autolayout.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

namespace {

struct Script {
  // Which optional widget the screen builds this frame.
  std::string scene = "plain";
  float mouse_x = -10.f, mouse_y = -10.f;
  bool down = false, just_pressed = false, just_released = false;
  bool press_moved = false;
  DefaultAction action = DefaultAction::None;
  bool focus_scene_widget = false;

  // What the build saw, for the assertions.
  EntityID widget_id = -1;
  EntityID second_id = -1;
  EntityID callback_target_id = -1;
  float slider_value = 0.25f;
  size_t dropdown_index = 0;
  int shortcut_calls = 0;
  bool raw_dropdown_open = true;
};
Script g;

Entity *entity_of(EntityID id) {
  auto opt = UICollectionHolder::getEntityForID(id);
  return opt.valid() ? &opt.asE() : nullptr;
}

struct BuildUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    ctx.mouse.pos = {g.mouse_x, g.mouse_y};
    ctx.mouse.left_down = g.down;
    ctx.mouse.just_pressed = g.just_pressed;
    ctx.mouse.just_released = g.just_released;
    ctx.mouse.press_moved = g.press_moved;
    ctx.mouse.moved_this_frame = g.press_moved;

    // A plain screen under everything: buttons and labels, no optional
    // feature anywhere in it.
    for (int i = 0; i < 10; ++i) {
      button(ctx, mk(entity, 100 + i),
             ComponentConfig{}
                 .with_size({pixels(120), pixels(28)})
                 .with_absolute_position(20.f + 130.f * (i % 5),
                                         480.f + 40.f * (i / 5))
                 .with_label("Play"));
    }

    if (g.scene == "scroll") {
      auto make_view = [&](int id, float x) {
        auto view = div(ctx, mk(entity, id),
                        ComponentConfig{}
                            .with_size({pixels(200), pixels(80)})
                            .with_absolute_position(x, 20)
                            .with_flex_direction(FlexDirection::Column)
                            .with_overflow(Overflow::Scroll, Axis::Y));
        div(ctx, mk(view.ent(), 0),
            ComponentConfig{}.with_size({pixels(180), pixels(400)}));
        auto &scroll = view.ent().get<HasScrollView>();
        scroll.sync_group = 7;
        scroll.scroll_smoothing = 0.25f;
        return view.ent().id;
      };
      g.widget_id = make_view(0, 20);
      g.second_id = make_view(1, 300);
    } else if (g.scene == "slider") {
      auto result = slider(
          ctx, mk(entity, 0), g.slider_value,
          ComponentConfig{}
              .with_size({pixels(360), pixels(36)})
              .with_absolute_position(20, 20));
      g.widget_id = result.id();
    } else if (g.scene == "tray") {
      auto t = tray(ctx, mk(entity, 0),
                    ComponentConfig{}
                        .with_size({pixels(300), pixels(40)})
                        .with_absolute_position(20, 20)
                        .with_flex_direction(FlexDirection::Row));
      g.widget_id = t.id();
      for (int i = 0; i < 3; ++i)
        button(ctx, mk(t.ent(), i),
               ComponentConfig{}
                   .with_size({pixels(90), pixels(36)})
                   .with_label("Item"));
      if (g.focus_scene_widget)
        ctx.set_focus(g.widget_id, FocusSource::Explicit);
    } else if (g.scene == "dropdown") {
      std::vector<std::string> options{"Low", "Medium", "High"};
      auto result = dropdown(
          ctx, mk(entity, 0), options, g.dropdown_index,
          ComponentConfig{}
              .with_size({pixels(240), pixels(36)})
              .with_absolute_position(20, 20));
      g.widget_id = result.id();
    } else if (g.scene == "raw_dropdown") {
      // HasDropdownState without imm dropdown()'s own outside-press
      // handling, so CloseDropdownOnClickOutside is the only thing that can
      // close it.
      auto d = div(ctx, mk(entity, 0),
                   ComponentConfig{}
                       .with_size({pixels(200), pixels(40)})
                       .with_absolute_position(20, 20));
      g.widget_id = d.id();
      auto &state = d.ent().addComponentIfMissing<HasDropdownState>(
          HasDropdownState::Options{"Low", "High"},
          [](HasDropdownState &) {
            return HasDropdownState::Options{"Low", "High"};
          });
      d.ent().addComponentIfMissing<HasChildrenComponent>();
      state.on = g.raw_dropdown_open;
      state.changed_since = true;
    } else if (g.scene == "shortcut") {
      auto b = button(
          ctx, mk(entity, 0),
          ComponentConfig{}
              .with_size({pixels(160), pixels(36)})
              .with_absolute_position(20, 20)
              .with_label("Save")
              .with_shortcut(DefaultAction::MenuBack,
                             [](Entity &) {
                               g.shortcut_calls++;
                               return true;
                             }));
      g.widget_id = b.id();
      if (g.focus_scene_widget)
        ctx.set_focus(g.widget_id, FocusSource::Explicit);
    } else if (g.scene == "drag_group") {
      auto group = div(ctx, mk(entity, 0),
                       ComponentConfig{}
                           .with_size({pixels(200), pixels(200)})
                           .with_absolute_position(20, 20)
                           .with_flex_direction(FlexDirection::Column)
                           .with_draggable_children());
      g.widget_id = group.id();
      for (int i = 0; i < 4; ++i)
        div(ctx, mk(group.ent(), i),
            ComponentConfig{}.with_size({pixels(200), pixels(50)}));
    } else if (g.scene == "callback_scroll") {
      // The feature doesn't exist when the layout passes run. A click
      // handler creates it, and the scroll passes after HandleClicks have
      // to see it -- this is the case a build-pass snapshot gets wrong.
      auto target = div(ctx, mk(entity, 0),
                        ComponentConfig{}
                            .with_size({pixels(200), pixels(80)})
                            .with_absolute_position(300, 20));
      g.callback_target_id = target.id();
      auto b = button(ctx, mk(entity, 1),
                      ComponentConfig{}
                          .with_size({pixels(160), pixels(36)})
                          .with_absolute_position(20, 20)
                          .with_label("Open"));
      g.widget_id = b.id();
      b.ent().get<HasClickListener>().cb = [](Entity &) {
        if (Entity *e = entity_of(g.callback_target_id))
          e->addComponentIfMissing<HasScrollView>();
      };
    }

    if (g.action != DefaultAction::None)
      ctx.last_action = g.action;
  }
};

SystemManager systems;

void frame(float x = -10.f, float y = -10.f, bool down = false,
           bool just_pressed = false, bool just_released = false,
           bool press_moved = false) {
  g.mouse_x = x;
  g.mouse_y = y;
  g.down = down;
  g.just_pressed = just_pressed;
  g.just_released = just_released;
  g.press_moved = press_moved;
  systems.run(1.f / 60.f);
  g.action = DefaultAction::None;
}

// Stop building the scene and wait out the retirement grace, so the next
// scene starts from a screen that really doesn't have the feature.
void retire_scene() {
  g.scene = "plain";
  g.focus_scene_widget = false;
  for (int i = 0; i < 8; ++i)
    frame();
}

std::size_t ran(UIFeature f) {
  return ui_pass_gate_stats().ran[ui_feature_index(f)];
}
std::size_t skipped(UIFeature f) {
  return ui_pass_gate_stats().skipped[ui_feature_index(f)];
}
void clear_stats() { ui_pass_gate_stats().clear(); }

} // namespace

int main() {
  printf("=== UI pass skipping ===\n\n");
  ui_retire_grace_frames = 2;
  ui::setup_with_resolution<>(systems, {800, 600},
                              std::make_unique<BuildUI>());

  // --- A plain screen skips every optional pass ---------------------------
  frame();
  frame();
  clear_stats();
  const auto candidates_before = EntityCollection::stats().membership_candidates;
  frame();
  const auto candidates =
      EntityCollection::stats().membership_candidates - candidates_before;
  printf("  plain: ran=%zu skipped=%zu candidates=%zu mask=%u\n",
         ui_pass_gate_stats().total_ran(), ui_pass_gate_stats().total_skipped(),
         candidates, ui_features_present());
  CHECK(ui_features_present() == 0);
  CHECK(ui_pass_gate_stats().total_ran() == 0);
  // Measure, dropdown options and drag-group pre-layout in the layout half;
  // shortcuts, exclusivity, scrollbar drag, tray, scroll input, scroll
  // sync, dropdown close, drags and drag groups after it.
  CHECK(ui_pass_gate_stats().total_skipped() == 12);
  CHECK(skipped(UIFeature::Scroll) == 4);
  CHECK(skipped(UIFeature::Dropdown) == 2);
  CHECK(skipped(UIFeature::DragGroups) == 2);
  // The candidate lists that are left are the passes a plain screen needs:
  // three UIComponent walks, the clicks, and the layout root. Exclusivity
  // and hit resolution used to add two more full UIComponent copies.
  {
    std::size_t ui_components = 0, clicks = 0;
    for (auto &e : UICollectionHolder::get().collection.get_entities()) {
      if (!e) continue;
      if (e->has<UIComponent>()) ++ui_components;
      if (e->has<HasClickListener>() && e->has<UIComponent>()) ++clicks;
    }
    printf("  plain entities: ui=%zu clicks=%zu\n", ui_components, clicks);
    CHECK(candidates == 3 * ui_components + clicks + 1);
  }

  // --- Scroll appears mid-run, glides, syncs, and outlives the build -----
  g.scene = "scroll";
  clear_stats();
  frame();
  CHECK(ran(UIFeature::Scroll) == 4);
  CHECK((ui_features_present() &
         static_cast<unsigned>(UIFeature::Scroll)) != 0);
  Entity *view = entity_of(g.widget_id);
  Entity *follower = entity_of(g.second_id);
  CHECK(view != nullptr && follower != nullptr);
  if (view && follower) {
    auto &scroll = view->get<HasScrollView>();
    CHECK(scroll.content_size.y > scroll.viewport_or_zero().y);
    // Momentum: the target moves, the offset eases toward it over frames.
    scroll.scroll_target.y = 120.f;
    frame();
    const float after_one = view->get<HasScrollView>().scroll_offset.y;
    frame();
    const float after_two = view->get<HasScrollView>().scroll_offset.y;
    CHECK(after_one > 0.f && after_one < 120.f);
    CHECK(after_two > after_one);
    CHECK(follower->get<HasScrollView>().scroll_target.y == 120.f);

    // Nothing builds the views now, but their entities are inside the
    // retirement grace and sync never checked was_rendered_to_screen. A
    // build-pass mask would call this screen scroll-free and strand the
    // follower.
    g.scene = "plain";
    view->get<HasScrollView>().scroll_target.y = 60.f;
    clear_stats();
    frame();
    CHECK(ran(UIFeature::Scroll) == 4);
    CHECK(follower->get<HasScrollView>().scroll_target.y == 60.f);
  }
  retire_scene();
  clear_stats();
  frame();
  CHECK(ran(UIFeature::Scroll) == 0);

  // --- A click handler creates the feature a later pass needs ------------
  g.scene = "callback_scroll";
  frame();
  clear_stats();
  frame(60, 38, true, true); // press the button
  printf("  callback scroll: ran=%zu skipped=%zu\n", ran(UIFeature::Scroll),
         skipped(UIFeature::Scroll));
  // Measure and scrollbar drag ran before the click existed, so they
  // skipped. Scroll input and sync come after HandleClicks and ran.
  CHECK(skipped(UIFeature::Scroll) == 2);
  CHECK(ran(UIFeature::Scroll) == 2);
  frame(60, 38, false, false, true);
  retire_scene();

  // --- Slider drag, from a screen that had no drag listeners --------------
  g.scene = "slider";
  g.slider_value = 0.25f;
  frame();
  clear_stats();
  frame();
  CHECK(ran(UIFeature::DragListeners) == 1);
  frame(60, 38, true, true);                 // grab the track
  frame(320, 38, true, false, false, true);  // drag right, outside the thumb
  frame(320, 38, false, false, true);        // release
  frame();
  printf("  slider value=%.3f\n", g.slider_value);
  CHECK(g.slider_value > 0.7f);
  retire_scene();

  // --- Tray arrows ---------------------------------------------------------
  g.scene = "tray";
  g.focus_scene_widget = true;
  frame();
  clear_stats();
  g.action = DefaultAction::WidgetRight;
  frame();
  CHECK(ran(UIFeature::Tray) == 1);
  Entity *tray_entity = entity_of(g.widget_id);
  CHECK(tray_entity != nullptr);
  if (tray_entity)
    CHECK(tray_entity->get<HasTray>().selection_index == 1);
  retire_scene();

  // --- Shortcuts, and an action nobody handles ----------------------------
  g.scene = "shortcut";
  g.focus_scene_widget = true;
  g.shortcut_calls = 0;
  frame();
  clear_stats();
  g.action = DefaultAction::MenuBack;
  frame();
  CHECK(ran(UIFeature::Shortcuts) == 1);
  CHECK(g.shortcut_calls == 1);
  retire_scene();
  clear_stats();
  g.action = DefaultAction::MenuBack;
  frame();
  CHECK(skipped(UIFeature::Shortcuts) == 1);
  CHECK(g.shortcut_calls == 1);

  // --- The dropdown closer keeps its mouse edge while skipped ------------
  // Press on a dropdown-free screen, build an open dropdown with the
  // button still down, then release outside it. If the skipped pass had
  // dropped prev_mouse_down, the release wouldn't read as a click and the
  // dropdown would stay open.
  frame(500, 300, true, true);
  g.scene = "raw_dropdown";
  g.raw_dropdown_open = true;
  frame(500, 300, true);
  Entity *raw = entity_of(g.widget_id);
  CHECK(raw != nullptr && raw->get<HasDropdownState>().on);
  // UpdateDropdownOptions built the option entities on the frame the
  // dropdown first appeared.
  CHECK(raw != nullptr &&
        raw->get<HasChildrenComponent>().children.size() == 2);
  g.raw_dropdown_open = true; // build would reopen it; the pass runs after
  frame(500, 300, false, false, true);
  raw = entity_of(g.widget_id);
  CHECK(raw != nullptr);
  if (raw)
    CHECK(!raw->get<HasDropdownState>().on);
  retire_scene();

  // --- A real dropdown opens, claims input, and gives it back -------------
  g.scene = "dropdown";
  g.dropdown_index = 0;
  frame();
  frame(80, 38, true, true);   // press the trigger
  frame(80, 38, false, false, true);
  frame();                     // build sees the click and opens
  Entity *dropdown_entity = entity_of(g.widget_id);
  CHECK(dropdown_entity != nullptr);
  const bool open =
      dropdown_entity && dropdown_entity->get<HasDropdownState>().on;
  printf("  dropdown open=%d mask=%u\n", open, ui_features_present());
  CHECK(open);
  // Open means an options tray, a scroll view inside it, and exclusivity.
  CHECK((ui_features_present() &
         static_cast<unsigned>(UIFeature::InputExclusivity)) != 0);
  clear_stats();
  frame();
  CHECK(ran(UIFeature::InputExclusivity) == 1);
  auto *ctx = EntityHelper::get_singleton_cmp<DefaultUIContext>();
  CHECK(ctx != nullptr && ctx->input_gates.size() == 1);
  // Outside press closes it in the build; exclusivity still runs that
  // frame to remove the gate it added, then stops.
  frame(600, 400, true, true);
  dropdown_entity = entity_of(g.widget_id);
  CHECK(dropdown_entity != nullptr &&
        !dropdown_entity->get<HasDropdownState>().on);
  // The gate is gone in the same frame the tag went away, not a frame
  // later and not never.
  CHECK(ctx != nullptr && ctx->input_gates.empty());
  clear_stats();
  frame(600, 400, false, false, true);
  printf("  after close: exclusivity ran=%zu skipped=%zu\n",
         ran(UIFeature::InputExclusivity),
         skipped(UIFeature::InputExclusivity));
  clear_stats();
  frame();
  CHECK(skipped(UIFeature::InputExclusivity) == 1);
  retire_scene();

  // --- Drag groups: idle costs nothing, a drag still reorders -------------
  g.scene = "drag_group";
  frame();
  clear_stats();
  const auto tag_rebuilds =
      EntityCollection::stats().tag_membership_rebuilds;
  frame(); // idle, group present
  CHECK(ran(UIFeature::DragGroups) == 1);     // post-layout only
  CHECK(skipped(UIFeature::DragGroups) == 1); // pre-layout needs a drag
  CHECK(EntityCollection::stats().tag_membership_rebuilds == tag_rebuilds);

  auto *state = EntityHelper::get_singleton_cmp<DragGroupState>();
  CHECK(state != nullptr);
  frame(120, 45, true, true);                  // press the first row
  CHECK(state && state->armed);
  frame(120, 180, true, false, false, true);   // drag it down
  printf("  drag: dragging=%d hover=%d\n", state ? state->dragging : 0,
         state ? state->hover_index : -1);
  CHECK(state && state->dragging);
  // The group stops being built mid-drag. Releasing and cleaning up the
  // overlay are the post-layout pass's job, so it has to keep running.
  g.scene = "plain";
  clear_stats();
  frame(120, 180, false, false, true);
  CHECK(ran(UIFeature::DragGroups) >= 1);
  CHECK(state && !state->dragging);
  retire_scene();

  // --- Back to plain, and the passes go quiet again ------------------------
  clear_stats();
  frame();
  printf("  plain again: ran=%zu skipped=%zu mask=%u\n",
         ui_pass_gate_stats().total_ran(), ui_pass_gate_stats().total_skipped(),
         ui_features_present());
  CHECK(ui_pass_gate_stats().total_ran() == 0);
  CHECK(ui_pass_gate_stats().total_skipped() == 12);

  // --- Tag membership follows a toggle in the same frame ------------------
  {
    auto &coll = UICollectionHolder::get().collection;
    Entity *some = nullptr;
    for (auto &e : coll.get_entities())
      if (e && e->has<UIComponent>() && e->get<UIComponent>().parent >= 0) {
        some = e.get();
        break;
      }
    CHECK(some != nullptr);
    if (some) {
      const auto tag = static_cast<TagId>(DragTag::Group);
      CHECK(coll.tagged_for(tag).empty());
      some->enableTag(tag);
      CHECK(coll.tagged_for(tag).size() == 1);
      // Toggling a tag it already has isn't a change, so it isn't a rebuild.
      const auto rebuilds = EntityCollection::stats().tag_membership_rebuilds;
      some->enableTag(tag);
      CHECK(coll.tagged_for(tag).size() == 1);
      CHECK(EntityCollection::stats().tag_membership_rebuilds == rebuilds);
      some->disableTag(tag);
      CHECK(coll.tagged_for(tag).empty());
    }
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}
