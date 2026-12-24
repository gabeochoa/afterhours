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
    select_.context = &ctx();
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponent>() && e->has<SelectOnFocus>() &&
          e->has<HasClickListener>())
        select_.for_each_with(*e, e->get<UIComponent>(),
                             e->get<SelectOnFocus>(),
                             e->get<HasClickListener>(), 0.f);
    EndUIContextManager<TestInputAction> end;
    end.for_each_with(h.context_entity(), ctx(), 0.f);
    ctx().last_action = TestInputAction::None;
  }

  void tab() { ctx().last_action = TestInputAction::WidgetNext; }

  HandleSelectOnFocus<TestInputAction> select_; // tracks last frame
};

// Pane named after its div, before its children, as an app would.
struct Panes {
  EntityID sidebar = -1, pane[2] = {-1, -1};
  EntityID button_id[2][3] = {{-1, -1, -1}, {-1, -1, -1}};
  int activate = -1;
  bool children[2] = {true, true};
  bool hide_left_second = false;
  bool scope[2] = {true, true};

  void frame(Rig &r) { r.frame([&] { build(r); }); }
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
  p.frame(r);
  CHECK(r.ctx().active_focus_scope() == p.pane[1]);
  CHECK(r.ctx().has_focus(p.button_id[1][0])); // not the sidebar, not left
  r.tab();
  p.frame(r);
  CHECK(r.ctx().has_focus(p.button_id[1][1])); // and Tab stays there
}

TEST(each_pane_gets_its_caret_back) {
  Rig r;
  Panes p;
  p.activate = 0;
  p.frame(r);
  r.ctx().set_focus(p.button_id[0][2]);
  p.frame(r);
  CHECK(r.ctx().remembered_focus(p.pane[0]) == p.button_id[0][2]);

  p.activate = 1;
  p.frame(r);
  CHECK(r.ctx().has_focus(p.button_id[1][0])); // first visit: first stop
  r.tab();
  p.frame(r);
  CHECK(r.ctx().has_focus(p.button_id[1][1]));

  CHECK(r.ctx().set_active_focus_scope(p.pane[0]));
  CHECK(r.ctx().has_focus(p.button_id[0][2]));
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  CHECK(r.ctx().has_focus(p.button_id[1][1]));

  r.ctx().set_focus(p.button_id[1][2]);
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  CHECK(r.ctx().has_focus(p.button_id[1][2]));
}

TEST(a_click_in_the_other_pane_is_not_undone) {
  Rig r;
  Panes p;
  p.activate = 0;
  p.frame(r);
  r.ctx().set_focus(p.button_id[0][1]);
  p.frame(r);

  r.ctx().set_focus(p.button_id[1][2], FocusSource::Pointer);
  p.frame(r);
  CHECK(r.ctx().has_focus(p.button_id[1][2]));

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
    p.frame(r);
    CHECK(r.ctx().has_focus(r.ctx().ROOT)); // not the sidebar
    p.children[1] = true;
    p.frame(r);
    CHECK(r.ctx().has_focus(p.button_id[1][0]));
  }
  {
    Rig r;
    Panes p;
    p.activate = 1;
    r.ctx().grab_initial_focus = false;
    p.frame(r);
    CHECK(r.ctx().has_focus(r.ctx().ROOT));
    r.tab();
    p.frame(r);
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
  p.activate = 1;
  CHECK(r.ctx().set_active_focus_scope(p.pane[1]));
  r.frame(build);
  CHECK(r.ctx().has_focus(modal_button));
  CHECK(r.ctx().remembered_focus(p.pane[0]) == p.button_id[0][2]);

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
  p.frame(r);
  r.ctx().set_focus(p.button_id[0][1]);
  p.frame(r);
  p.activate = 1;
  p.frame(r);

  p.hide_left_second = true;
  p.activate = 0;
  p.frame(r);
  CHECK(r.ctx().has_focus(p.button_id[0][0]));
  p.hide_left_second = false;

  CHECK(!r.ctx().set_active_focus_scope(p.sidebar)); // not a scope
  CHECK(!r.ctx().set_active_focus_scope(99999));
  r.ctx().forget_focus_scope(p.pane[0]);
  CHECK(r.ctx().active_focus_scope() == r.ctx().ROOT);
  CHECK(r.ctx().remembered_focus(p.pane[0]) == r.ctx().ROOT);

  p.activate = 1;
  p.frame(r);
  CHECK(r.ctx().active_focus_scope() == p.pane[1]);
  p.scope[1] = false;
  p.activate = -1;
  p.frame(r);
  CHECK(r.ctx().active_focus_scope() == r.ctx().ROOT);
  CHECK(r.ctx().remembered_focus(p.pane[1]) == r.ctx().ROOT);
}

TEST(a_dead_scope_does_not_hand_its_caret_to_the_next_pane) {
  Rig r;
  Panes p;
  p.activate = 0;
  p.frame(r);
  r.ctx().set_focus(p.button_id[0][2]);
  p.frame(r);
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
  p.frame(r);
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
