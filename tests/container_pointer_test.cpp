// container_pointer_test.cpp
// A div can be asked clicked() / pressed_inside() /
// pointer_inside_non_consuming(), and the answers come from the same hit walk
// that picks click targets. These tests drive whole press sequences and read
// each answer on the next build, the way a screen does, rather than peeking
// at the component the resolver wrote.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

struct Mouse {
  float x = -10, y = -10;
  bool down = false, pressed = false, released = false, moved = false;
};

// The post-layout systems that matter here, in app order, plus the active
// bookkeeping EndUIContextManager does (a press in empty space claims a fake
// target, a release lets go).
void run_systems(ImmTestHarness &h, Mouse m) {
  auto &ctx = h.context();
  ctx.mouse.pos = {m.x, m.y};
  ctx.mouse.left_down = m.down;
  ctx.mouse.just_pressed = m.pressed;
  ctx.mouse.just_released = m.released;
  ctx.mouse.press_moved = m.moved;
  if (m.pressed)
    ctx.mouse.press_pos = ctx.mouse.pos;
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
  if (ctx.mouse.left_down && ctx.is_active(ctx.ROOT))
    ctx.set_active(ctx.FAKE);
  else if (!ctx.mouse.left_down)
    ctx.set_active(ctx.ROOT);
}

ComponentConfig box(float x, float y, float w = 200, float h = 80) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_absolute_position(x, y);
}

} // namespace

TEST(a_card_clicks_and_a_button_inside_it_still_wins_its_area) {
  ImmTestHarness h;
  bool card_clicked = false, card_pressed = false;
  int button_fired = 0;
  EntityID card_id = -100;
  auto emit = [&] {
    auto card = div(h.context(), mk(h.root(), 0), box(0, 0));
    card_id = card.ent().id;
    card_clicked = card.clicked();
    card_pressed = card.pressed_inside();
    auto btn = button(h.context(), mk(card.ent(), 0),
                      box(10, 10, 60, 30).with_label("Go"));
    btn.ent().get<HasClickListener>().cb = [&](Entity &) { ++button_fired; };
  };
  auto frame = [&](Mouse m) {
    h.begin_frame(); emit(); h.layout_only(); run_systems(h, m);
    h.begin_frame(); emit(); // read what the resolution published
  };

  frame({150, 40, true, true});
  CHECK(card_clicked);
  CHECK(card_pressed);
  CHECK(button_fired == 0);
  // Not a Tab stop and not a focus thief: button() is the keyboard door.
  CHECK(!h.context().is_tab_focusable(
      UICollectionHolder::getEntityForID(card_id).asE()));
  CHECK(!h.context().has_focus(card_id));

  frame({150, 40, false, false, true});
  CHECK(!card_clicked); // press mode fired on the press, not again here
  CHECK(!card_pressed);

  frame({30, 20, true, true}); // on the button, which is inside the card
  CHECK(button_fired == 1);
  CHECK(!card_clicked);
  CHECK(!card_pressed);
  frame({30, 20, false, false, true});
}

TEST(an_unqueried_div_blocks_nothing_and_a_stale_query_expires) {
  ImmTestHarness h;
  int button_fired = 0;
  bool ask = false, cover_clicked = false;
  auto emit = [&] {
    auto btn = button(h.context(), mk(h.root(), 0),
                      box(0, 0, 100, 40).with_label("Under"));
    btn.ent().get<HasClickListener>().cb = [&](Entity &) { ++button_fired; };
    auto cover = div(h.context(), mk(h.root(), 1), box(0, 0));
    if (ask)
      cover_clicked = cover.clicked();
  };
  auto frame = [&](Mouse m) {
    h.begin_frame(); emit(); h.layout_only(); run_systems(h, m);
    h.begin_frame(); emit();
  };
  frame({50, 20, true, true});
  CHECK(button_fired == 1); // decorative cover, nobody asked it anything
  frame({50, 20, false, false, true});

  ask = true;
  frame({50, 20, true, true});
  CHECK(cover_clicked);
  CHECK(button_fired == 1); // asked about, so now it really is on top
  // The screen stops asking from here on; the query must not linger. (The
  // release frame also settles the request this test's read-back build made,
  // which a real app's single build per frame wouldn't leave behind.)
  ask = false;
  frame({50, 20, false, false, true});
  frame({50, 20, true, true});
  CHECK(button_fired == 2);
}

TEST(layer_modal_gate_clip_and_hidden_all_hold) {
  ImmTestHarness h;
  bool low = false, high = false, gated = false, clipped = false,
       hidden = false;
  EntityID gated_id = -100;
  auto emit = [&] {
    // Higher layer but visited first: paint order alone would pick low.
    auto hi = div(h.context(), mk(h.root(), 0),
                  box(0, 0, 100, 60).with_render_layer(5));
    high = hi.clicked();
    auto lo = div(h.context(), mk(h.root(), 1), box(0, 0));
    low = lo.clicked();
    auto g = div(h.context(), mk(h.root(), 2), box(300, 0, 100, 60));
    gated_id = g.ent().id;
    gated = g.clicked();
    auto clip = div(h.context(), mk(h.root(), 3),
                    box(0, 200, 100, 50).with_overflow(Overflow::Hidden));
    auto inner = div(h.context(), mk(clip.ent(), 0), box(0, 0, 100, 120));
    clipped = inner.clicked();
    auto hid = div(h.context(), mk(h.root(), 4),
                   box(500, 0, 100, 60).with_hidden(true));
    hidden = hid.clicked();
  };
  auto frame = [&](Mouse m) {
    h.begin_frame(); emit(); h.layout_only(); run_systems(h, m);
    h.begin_frame(); emit();
  };
  h.begin_frame(); emit(); // learn the gated id before installing the gate
  h.context().add_input_gate("modal", [gated_id](EntityID id) {
    return id != gated_id;
  });

  frame({50, 30, true, true});
  CHECK(high);
  CHECK(!low);
  frame({50, 30, false, false, true});
  frame({350, 30, true, true});
  CHECK(!gated);
  frame({350, 30, false, false, true});
  frame({50, 280, true, true}); // inside the child, below the clip's edge
  CHECK(!clipped);
  frame({50, 280, false, false, true});
  frame({50, 220, true, true});
  CHECK(clipped);
  frame({50, 220, false, false, true});
  frame({550, 30, true, true});
  CHECK(!hidden);
}

TEST(release_mode_matches_a_button_through_the_whole_gesture) {
  ImmTestHarness h;
  bool clicked = false, pressed = false;
  auto emit = [&] {
    auto card = div(h.context(), mk(h.root(), 0),
                    box(0, 0).with_click_activation(
                        ClickActivationMode::Release));
    clicked = card.clicked();
    pressed = card.pressed_inside();
    div(h.context(), mk(h.root(), 1), box(300, 0, 50, 50));
  };
  auto frame = [&](Mouse m) {
    h.begin_frame(); emit(); h.layout_only(); run_systems(h, m);
    h.begin_frame(); emit();
  };
  frame({100, 40, true, true});
  CHECK(!clicked);
  CHECK(pressed);
  frame({400, 40, true, false, false, true}); // dragged off, still held
  CHECK(!clicked);
  CHECK(!pressed);
  frame({100, 40, true, false, false, true}); // back on: the press is its
  CHECK(pressed);
  frame({100, 40, false, false, true});
  CHECK(clicked);
  CHECK(!pressed);

  frame({100, 40, true, true});
  frame({400, 40, false, false, true}); // releasing elsewhere cancels
  CHECK(!clicked);

  frame({210, 40, true, true}); // press in empty space, just beside it
  frame({195, 40, true});       // slip in under the drag threshold
  CHECK(!pressed);
  frame({195, 40, false, false, true});
  CHECK(!clicked);
}

TEST(a_disabled_card_blocks_like_a_disabled_button_but_can_be_inspected) {
  ImmTestHarness h;
  int button_fired = 0;
  bool clicked = false, pressed = false, inspected = false;
  auto emit = [&] {
    auto btn = button(h.context(), mk(h.root(), 0),
                      box(0, 0, 100, 40).with_label("Under"));
    btn.ent().get<HasClickListener>().cb = [&](Entity &) { ++button_fired; };
    auto card = div(h.context(), mk(h.root(), 1),
                    box(0, 0).with_disabled(true));
    clicked = card.clicked();
    pressed = card.pressed_inside();
    inspected = card.pointer_inside_non_consuming();
  };
  auto frame = [&](Mouse m) {
    h.begin_frame(); emit(); h.layout_only(); run_systems(h, m);
    h.begin_frame(); emit();
  };
  frame({50, 20, true, true});
  CHECK(!clicked);
  CHECK(!pressed);
  CHECK(button_fired == 0);
  CHECK(inspected); // an inspector wants the card it can see
}

TEST(the_inspector_question_eats_no_click_and_picks_the_topmost) {
  ImmTestHarness h;
  int button_fired = 0;
  bool lower = false, upper = false, gated = false;
  EntityID gated_id = -100;
  auto emit = [&] {
    auto btn = button(h.context(), mk(h.root(), 0),
                      box(0, 0, 100, 40).with_label("Real"));
    btn.ent().get<HasClickListener>().cb = [&](Entity &) { ++button_fired; };
    auto lo = div(h.context(), mk(h.root(), 1), box(0, 0));
    lower = lo.pointer_inside_non_consuming();
    auto up = div(h.context(), mk(h.root(), 2), box(20, 10, 100, 60));
    upper = up.pointer_inside_non_consuming();
    auto g = div(h.context(), mk(h.root(), 3),
                 box(300, 0, 100, 60).with_render_layer(9));
    gated_id = g.ent().id;
    gated = g.pointer_inside_non_consuming();
  };
  auto frame = [&](Mouse m) {
    h.begin_frame(); emit(); h.layout_only(); run_systems(h, m);
    h.begin_frame(); emit();
  };
  h.begin_frame(); emit();
  h.context().add_input_gate("modal",
                             [gated_id](EntityID id) { return id != gated_id; });

  frame({50, 20, true, true}); // under both divs, on the button's spot
  CHECK(upper);
  CHECK(!lower);
  CHECK(button_fired == 1); // asking never made a div a candidate
  frame({50, 20, false, false, true});
  frame({350, 30, false, false}); // gated out, high layer or not
  CHECK(!gated);
  CHECK(!upper && !lower);
}

TEST(a_tap_under_a_draggable_parent_clicks_on_release_only) {
  ImmTestHarness h;
  bool clicked = false;
  auto emit = [&] {
    auto parent = div(h.context(), mk(h.root(), 0), box(0, 0, 300, 120));
    parent.ent().addComponentIfMissing<HasDragListener>([](Entity &) {});
    auto card = div(h.context(), mk(parent.ent(), 0), box(10, 10, 100, 60));
    clicked = card.clicked();
  };
  auto frame = [&](Mouse m) {
    h.begin_frame(); emit(); h.layout_only(); run_systems(h, m);
    h.begin_frame(); emit();
  };
  frame({50, 40, true, true});
  CHECK(!clicked); // it may still become the parent's drag
  frame({50, 40, false, false, true});
  CHECK(clicked);

  frame({50, 40, true, true});
  frame({120, 40, true, false, false, true}); // parent claims the drag
  frame({50, 40, false, false, true, true});
  CHECK(!clicked);
}

TEST(a_probe_resolution_does_not_erase_the_frames_answers) {
  ImmTestHarness h;
  bool clicked = false;
  auto emit = [&] {
    auto card = div(h.context(), mk(h.root(), 0), box(0, 0));
    clicked = card.clicked();
  };
  h.begin_frame(); emit(); h.layout_only();
  run_systems(h, {100, 40, true, true});
  // e2e's click_label shape: move the mouse, resolve to see what covers a
  // point, put it back. The real click has to survive that.
  h.context().mouse.pos = {700, 500};
  ResolveHitTarget<ui_test::TestInputAction> probe;
  probe.context = &h.context();
  probe.resolve(false);
  h.begin_frame(); emit();
  CHECK(clicked);
}

TEST(a_stale_or_default_result_answers_no_pointer_question) {
  ElementResult empty;
  CHECK(!empty.clicked());
  CHECK(!empty.pressed_inside());
  CHECK(!empty.pointer_inside_non_consuming());
  CHECK(!empty.drag_down());
  CHECK(!empty.dragging());

  ImmTestHarness h;
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0), box(0, 0));
  h.layout_only();
  (void)card.clicked();
  run_systems(h, {100, 40, true, true});
  CHECK(card.clicked());
  // Retire it for real. The stored result must not abort, and must not
  // opt whatever recycles the shell into the hit walk.
  card.ent().cleanup = true;
  UICollectionHolder::get().collection.cleanup();
  CHECK(!card.live());
  CHECK(!card.clicked());
  CHECK(!card.pressed_inside());
  CHECK(!card.pointer_inside_non_consuming());
}

int main() { return ui_test::run_registered_tests("container pointer"); }
