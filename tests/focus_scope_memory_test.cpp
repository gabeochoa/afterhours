// Hanabi #335: focus per scope, with the app naming the active one. The
// rig runs HandleTabbing and EndUIContextManager around every build, so
// initial focus, Tab, frame-end memory and focus retention are the real
// systems rather than a model of them.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

struct Rig {
  ImmTestHarness h;
  UIContext<TestInputAction> &ctx() { return h.context(); }

  template <typename Build> void frame(Build &&build) {
    h.begin_frame();
    ctx().focus_source = FocusSource::Grab; // BeginUIContextManager
    build();
    h.layout_only();
    HandleTabbing<TestInputAction> tabbing;
    tabbing.context = &ctx();
    tabbing.begin_frame();
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponent>())
        tabbing.for_each_with(*e, e->get<UIComponent>(), 0.f);
    HandleSelectOnFocus<TestInputAction> &select = select_system();
    select.context = &ctx();
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponent>() && e->has<SelectOnFocus>() &&
          e->has<HasClickListener>())
        select.for_each_with(*e, e->get<UIComponent>(),
                             e->get<SelectOnFocus>(),
                             e->get<HasClickListener>(), 0.f);
    EndUIContextManager<TestInputAction> end;
    end.for_each_with(h.context_entity(), ctx(), 0.f);
    ctx().last_action = TestInputAction::None;
  }

  void tab() { ctx().last_action = TestInputAction::WidgetNext; }

private:
  // It tracks who was focused last frame, so it has to be the same system
  // every frame, as the registered one is.
  HandleSelectOnFocus<TestInputAction> &select_system() {
    if (!select_)
      select_ = std::make_unique<HandleSelectOnFocus<TestInputAction>>();
    return *select_;
  }
  std::unique_ptr<HandleSelectOnFocus<TestInputAction>> select_;
};

// Two panes and a sidebar, rebuilt from the same call sites every frame.
// `activate` is the pane index to name while building, -1 for none, and it
// is named after the pane div and before its children -- the order an app
// that knows which pane is focused actually has.
struct Panes {
  EntityID sidebar = -1, pane[2] = {-1, -1};
  EntityID button_id[2][3] = {{-1, -1, -1}, {-1, -1, -1}};
  int activate = -1;
  bool children[2] = {true, true};
  bool hide_left_second = false;
  bool scope[2] = {true, true};

  void build(Rig &r) {
    sidebar = button(r.ctx(), mk(r.h.root(), 9),
                     ComponentConfig{}
                         .with_size({pixels(70), pixels(30)})
                         .with_absolute_position(0, 0)
                         .with_label("side"))
                  .id();
    for (int i = 0; i < 2; ++i) {
      auto p = div(r.ctx(), mk(r.h.root(), i),
                   ComponentConfig{}
                       .with_size({pixels(200), pixels(200)})
                       .with_absolute_position(100.f + i * 300.f, 0)
                       .with_flex_direction(FlexDirection::Column)
                       .with_focus_scope(scope[i]));
      pane[i] = p.id();
      if (activate == i)
        r.ctx().set_active_focus_scope(p.id());
      if (!children[i])
        continue;
      for (int j = 0; j < 3; ++j) {
        ComponentConfig cfg = ComponentConfig{}
                                  .with_size({pixels(120), pixels(30)})
                                  .with_label("b");
        if (i == 0 && j == 1 && hide_left_second)
          cfg.with_hidden(true);
        button_id[i][j] = button(r.ctx(), mk(p.ent(), j), cfg).id();
      }
    }
  }
};

} // namespace

TEST(initial_focus_goes_to_the_active_pane) {
  Rig r;
  Panes p;
  p.activate = 1;
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().active_focus_scope() == p.pane[1]);
  CHECK(r.ctx().has_focus(p.button_id[1][0])); // not the sidebar, not left
  r.tab();
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().has_focus(p.button_id[1][1])); // and Tab stays there
}

TEST(each_pane_gets_its_caret_back) {
  Rig r;
  Panes p;
  p.activate = 0;
  r.frame([&] { p.build(r); });
  r.ctx().set_focus(p.button_id[0][2]);
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().remembered_focus(p.pane[0]) == p.button_id[0][2]);

  p.activate = 1;
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().has_focus(p.button_id[1][0])); // first visit: first stop
  r.tab();
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().has_focus(p.button_id[1][1]));

  // Restored by the switch itself, before any system runs, so a composer
  // built later in the pass knows it has the caret.
  CHECK(r.ctx().set_active_focus_scope(p.pane[0]));
  CHECK(r.ctx().has_focus(p.button_id[0][2]));
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  CHECK(r.ctx().has_focus(p.button_id[1][1]));

  // Naming the same pane every frame undoes nothing.
  r.ctx().set_focus(p.button_id[1][2]);
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  CHECK(r.ctx().has_focus(p.button_id[1][2]));
}

TEST(a_click_in_the_other_pane_is_not_undone) {
  Rig r;
  Panes p;
  p.activate = 0;
  r.frame([&] { p.build(r); });
  r.ctx().set_focus(p.button_id[0][1]);
  r.frame([&] { p.build(r); });

  // The person clicks the right pane; the app has not agreed yet, and the
  // library does not yank focus back to the active scope.
  r.ctx().set_focus(p.button_id[1][2], FocusSource::Pointer);
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().has_focus(p.button_id[1][2]));

  // Then the app names it, and keeps what was pressed rather than
  // restoring an older memory over it.
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  CHECK(r.ctx().has_focus(p.button_id[1][2]));
  CHECK(r.ctx().set_active_focus_scope(p.pane[0]));
  CHECK(r.ctx().has_focus(p.button_id[0][1]));
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  CHECK(r.ctx().has_focus(p.button_id[1][2]));
}

TEST(an_empty_pane_stays_pending_and_no_initial_focus_waits_for_tab) {
  {
    Rig r;
    Panes p;
    p.activate = 1;
    p.children[1] = false;
    r.frame([&] { p.build(r); });
    CHECK(r.ctx().has_focus(r.ctx().ROOT)); // not the sidebar
    p.children[1] = true;
    r.frame([&] { p.build(r); });
    CHECK(r.ctx().has_focus(p.button_id[1][0]));
  }
  {
    Rig r;
    Panes p;
    p.activate = 1;
    r.ctx().grab_initial_focus = false;
    r.frame([&] { p.build(r); });
    CHECK(r.ctx().has_focus(r.ctx().ROOT));
    r.tab();
    r.frame([&] { p.build(r); });
    CHECK(r.ctx().has_focus(p.button_id[1][0]));
  }
}

TEST(a_modal_keeps_focus_and_does_not_overwrite_the_pane) {
  Rig r;
  Panes p;
  p.activate = 0;
  EntityID modal_button = -1;
  bool modal = false;
  const auto build = [&] {
    p.build(r);
    if (modal)
      modal_button = button(r.ctx(), mk(r.h.root(), 20),
                            ComponentConfig{}
                                .with_size({pixels(120), pixels(30)})
                                .with_absolute_position(300, 300)
                                .with_label("ok"))
                         .id();
  };
  r.frame(build);
  r.ctx().set_focus(p.button_id[0][2]);
  r.frame(build);

  modal = true;
  r.frame(build);
  r.ctx().add_input_gate("modal", [&](EntityID id) {
    return id == -1 || r.ctx().contains_in_subtree(modal_button, id);
  });
  r.ctx().set_focus(modal_button);
  // Switching panes under the modal moves nothing yet.
  p.activate = 1;
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  r.frame(build);
  CHECK(r.ctx().has_focus(modal_button));
  CHECK(r.ctx().remembered_focus(p.pane[0]) == p.button_id[0][2]);

  // The modal closes and hands focus back where it found it; the pending
  // switch then lands in the pane the app named.
  r.ctx().remove_input_gate("modal");
  modal = false;
  r.ctx().set_focus(p.button_id[0][2]);
  r.frame(build);
  CHECK(r.ctx().has_focus(p.button_id[1][0]));
  p.activate = 0;
  CHECK(r.ctx().set_active_focus_scope(p.pane[0]));
  CHECK(r.ctx().has_focus(p.button_id[0][2])); // never the modal's button
}

TEST(hidden_dead_and_forgotten_scopes) {
  Rig r;
  Panes p;
  p.activate = 0;
  r.frame([&] { p.build(r); });
  r.ctx().set_focus(p.button_id[0][1]);
  r.frame([&] { p.build(r); });
  p.activate = 1;
  r.frame([&] { p.build(r); });

  // The remembered widget is hidden now: the pane's first stop, not a
  // caret in something nobody can see.
  p.hide_left_second = true;
  p.activate = 0;
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().has_focus(p.button_id[0][0]));
  p.hide_left_second = false;

  CHECK(!r.ctx().set_active_focus_scope(p.sidebar)); // not a scope
  CHECK(!r.ctx().set_active_focus_scope(99999));
  r.ctx().forget_focus_scope(p.pane[0]);
  CHECK(r.ctx().active_focus_scope() == r.ctx().ROOT);
  CHECK(r.ctx().remembered_focus(p.pane[0]) == r.ctx().ROOT);

  // A pane that stops being a scope is pruned with its memory.
  p.activate = 1;
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().active_focus_scope() == p.pane[1]);
  p.scope[1] = false;
  p.activate = -1;
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().active_focus_scope() == r.ctx().ROOT);
  CHECK(r.ctx().remembered_focus(p.pane[1]) == r.ctx().ROOT);
}

TEST(a_dead_scope_does_not_hand_its_caret_to_the_next_pane) {
  Rig r;
  Panes p;
  p.activate = 0;
  r.frame([&] { p.build(r); });
  r.ctx().set_focus(p.button_id[0][2]);
  r.frame([&] { p.build(r); });
  const EntityID dead = p.pane[0];
  UICollectionHolder::getEntityForIDEnforce(dead).cleanup = true;
  r.h.coll.cleanup();
  r.ctx().prune_focus_scopes();
  CHECK(r.ctx().active_focus_scope() == r.ctx().ROOT);
  CHECK(r.ctx().remembered_focus(dead) == r.ctx().ROOT);
}

TEST(nested_scope_focus_is_the_panes_memory_too) {
  Rig r;
  EntityID outer = -1, other = -1, inner_second = -1, other_first = -1;
  int activate = 0;
  const auto build = [&] {
    auto pane = div(r.ctx(), mk(r.h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(250), pixels(250)})
                        .with_absolute_position(0, 0)
                        .with_flex_direction(FlexDirection::Column)
                        .with_focus_scope());
    outer = pane.id();
    if (activate == 0)
      r.ctx().set_active_focus_scope(outer);
    button(r.ctx(), mk(pane.ent(), 0),
           ComponentConfig{}.with_size({pixels(100), pixels(30)}));
    auto inner = div(r.ctx(), mk(pane.ent(), 1),
                     ComponentConfig{}
                         .with_size({pixels(200), pixels(100)})
                         .with_flex_direction(FlexDirection::Column)
                         .with_focus_scope());
    button(r.ctx(), mk(inner.ent(), 0),
           ComponentConfig{}.with_size({pixels(100), pixels(30)}));
    inner_second = button(r.ctx(), mk(inner.ent(), 1),
                          ComponentConfig{}.with_size({pixels(100), pixels(30)}))
                       .id();
    auto second = div(r.ctx(), mk(r.h.root(), 1),
                      ComponentConfig{}
                          .with_size({pixels(250), pixels(250)})
                          .with_absolute_position(400, 0)
                          .with_focus_scope());
    other = second.id();
    if (activate == 1)
      r.ctx().set_active_focus_scope(other);
    other_first = button(r.ctx(), mk(second.ent(), 0),
                         ComponentConfig{}.with_size({pixels(100), pixels(30)}))
                      .id();
  };
  r.frame(build);
  r.ctx().set_focus(inner_second);
  r.frame(build);
  activate = 1;
  r.frame(build);
  CHECK(r.ctx().has_focus(other_first));
  CHECK(r.ctx().set_active_focus_scope(outer));
  CHECK(r.ctx().has_focus(inner_second));
}

TEST(reset_and_clearing_the_active_scope) {
  Rig r;
  Panes p;
  p.activate = 0;
  r.frame([&] { p.build(r); });
  CHECK(r.ctx().set_active_focus_scope(r.ctx().ROOT));
  CHECK(r.ctx().active_focus_scope() == r.ctx().ROOT);
  CHECK(r.ctx().has_focus(p.button_id[0][0])); // moves nothing
  r.ctx().reset();
  CHECK(r.ctx().remembered_focus(p.pane[0]) == r.ctx().ROOT);
}

TEST(coming_back_does_not_click_a_select_on_focus_widget) {
  Rig r;
  Panes p;
  int clicks = 0;
  const auto build = [&] {
    p.build(r);
    Entity &b = UICollectionHolder::getEntityForIDEnforce(p.button_id[0][1]);
    b.addComponentIfMissing<SelectOnFocus>();
    b.get<HasClickListener>().cb = [&](Entity &) { ++clicks; };
  };
  p.activate = 0;
  r.frame(build);
  r.ctx().set_focus(p.button_id[0][1]); // keyboard arrival: it selects
  r.frame(build);
  CHECK(clicks == 1);
  p.activate = 1;
  r.frame(build);
  p.activate = 0;
  r.frame(build);
  CHECK(r.ctx().has_focus(p.button_id[0][1]));
  CHECK(clicks == 1); // restored, not arrived
}

int main() { return ui_test::run_registered_tests("focus scope memory"); }
