// The drag composite and tab-strip drag, driven by real pointer sequences.
//
// Each frame rebuilds the screen, runs pre-layout, layout and post-layout at a
// fixed dt, and the screen consumes drop events the way an app does. That
// matters here more than usual: the flying preview has to survive the model
// reordering underneath it, which a test that pokes the state directly would
// never find out.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {
struct Env {
  ImmTestHarness h;
  DragGroupState *state = nullptr;
  HandleDragGroupsPreLayout<TestInputAction> pre;
  HandleDragGroupsPostLayout<TestInputAction> post;
  std::map<std::string, std::vector<std::string>> model;
  std::vector<std::string> tabs;
  size_t active_tab = 0;
  bool use_tabs = false;
  bool motion = true;
  float px = 0, py = 0;

  Env() {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    Entity &e = EntityHelper::createPermanentEntity();
    state = &e.addComponent<DragGroupState>();
    EntityHelper::registerSingleton<DragGroupState>(e);
  }

  void reset(bool tabs_scene = false, bool with_motion = true) {
    motion::set_reduced(false);
    motion::set_instant(false);
    post.clear_all_drag_tags(state);
    state->settling = false;
    state->glides.clear();
    state->active_motion.reset();
    imm::clear_existing_ui_elements();
    h.coll.cleanup();
    h.coll.merge_entity_arrays();
    state->reset_drag();
    state->events.clear();
    state->drag_outs.clear();
    use_tabs = tabs_scene;
    motion = with_motion;
    model = {{"shop", {"A", "B", "C", "D"}},
             {"loot", {"Gem"}},
             {"vault", {"Crown"}}};
    tabs = {"main.cpp", "ui.cpp", "notes.md", "build.log"};
    active_tab = 0;
    h.context().last_action = TestInputAction::None;
    frame(0, 0, false);
  }

  void consume() {
    for (auto &e : state->events) {
      if (use_tabs) {
        std::string moved = tabs[static_cast<size_t>(e.source_index)];
        tabs.erase(tabs.begin() + e.source_index);
        tabs.insert(tabs.begin() + std::min(e.target_index, (int)tabs.size()),
                    moved);
        continue;
      }
      auto &from = model[e.source_group_id];
      std::string moved = from[static_cast<size_t>(e.source_index)];
      from.erase(from.begin() + e.source_index);
      auto &to = model[e.target_group_id];
      to.insert(to.begin() + std::min(e.target_index, (int)to.size()), moved);
    }
    state->events.clear();
  }

  void build() {
    consume();
    h.begin_frame();
    h.context().render_cmds.clear();
    if (use_tabs) {
      auto cfg = ComponentConfig{}
                     .with_size({pixels(640), pixels(48)})
                     .with_absolute_position(20, 20)
                     .with_draggable_tabs();
      if (motion) cfg.with_drag_motion();
      tab_container(h.context(), mk(h.root(), 0), tabs, active_tab, cfg);
      return;
    }
    int c = 0;
    for (auto [name, gx] : std::vector<std::pair<const char *, float>>{
             {"shop", 20}, {"loot", 280}, {"vault", 540}}) {
      auto cfg = ComponentConfig{}
                     .with_size({pixels(220), pixels(280)})
                     .with_absolute_position(gx, 20)
                     .with_flex_direction(FlexDirection::Column)
                     .with_drag_group_id(name)
                     .with_debug_name(name);
      if (std::string(name) == "vault")
        cfg.with_drag_accept_from(std::vector<std::string>{});
      else
        cfg.with_drag_accept_from({"shop", "loot"});
      if (motion) cfg.with_drag_motion();
      auto group = div(h.context(), mk(h.root(), c++), cfg);
      for (auto &item : model[name]) {
        auto card = div(h.context(), mk_item(group.ent(), item),
                        ComponentConfig{}
                            .with_size({pixels(200), pixels(56)})
                            .with_custom_background({31, 82, 133, 255})
                            .with_label(item)
                            .with_font(UIComponent::DEFAULT_FONT, pixels(18))
                            .with_debug_name("card_" + item));
        (void)card;
      }
    }
  }

  void frame(float x, float y, bool down, bool just = false) {
    px = x;
    py = y;
    build();
    const float dt = 1.f / 60.f;
    pre.once(dt);
    h.layout_only();
    h.context().mouse.pos = {x, y};
    h.context().mouse.left_down = down;
    h.context().mouse.just_pressed = just;
    h.context().mouse.press_moved = down && !just;
    post.once(dt);
    h.coll.merge_entity_arrays();
  }

  void drag_to(float x, float y, int frames) {
    const float sx = px, sy = py;
    for (int i = 1; i <= frames; i++)
      frame(sx + (x - sx) * i / frames, sy + (y - sy) * i / frames, true);
  }
  void pick_up(float x, float y) {
    frame(x, y, true, true);
    frame(x + 10, y + 10, true);
    CHECK(state->dragging);
  }
  int run_until_settled(int most = 300) {
    int n = 0;
    while (state->settling && n < most) {
      frame(px, py, false);
      n++;
    }
    return n;
  }
  HasDragPreview *preview() {
    auto o = find_drag_tagged(DragTag::Overlay);
    return o && o.asE().has<HasDragPreview>()
               ? &o.asE().get<HasDragPreview>()
               : nullptr;
  }
};
Env &env() { static Env e; return e; }
constexpr float kShop = 130, kLoot = 390, kVault = 650;
} // namespace

TEST(the_preview_lifts_and_leans_into_the_throw) {
  Env &f = env();
  f.reset();
  f.pick_up(kShop, 48);
  f.drag_to(kShop + 220, 90, 10); // a fast sideways drag
  auto *p = f.preview();
  CHECK(p != nullptr);
  if (!p) return;
  CHECK(p->scale > 1.02f);
  CHECK(p->scale <= 1.06f);
  CHECK(p->rotation > 0.5f);
  CHECK(p->rotation <= 4.5f);
  CHECK(p->shadow);
  // Holding still lets the lean out again; the lift stays.
  for (int i = 0; i < 60; i++) f.frame(f.px, f.py, true);
  CHECK(std::abs(f.preview()->rotation) < 0.2f);
  CHECK(f.preview()->scale > 1.04f);
  f.frame(f.px, f.py, false);
}

TEST(siblings_glide_to_their_new_places_instead_of_jumping) {
  Env &f = env();
  f.reset();
  const float b_home = f.h.find("card_B")->rect().y;
  f.pick_up(kShop, 48);
  f.frame(kShop, 48, true);
  f.drag_to(kShop, 230, 6);
  f.frame(kShop, 230, true);
  // Layout has B at the top already. What is painted is still on its way.
  auto *b = f.h.find("card_B");
  CHECK(b->rect().y < b_home);
  auto opt = ui::UICollectionHolder::getEntityForID(b->id);
  CHECK(opt.asE().has<HasUIModifiers>());
  const float offset = opt.asE().get<HasUIModifiers>().translate_y;
  CHECK(offset > 2.f);
  CHECK(b->rect().y + offset <= b_home + 1.f);
  // And it arrives, exactly, with nothing left applied.
  for (int i = 0; i < 180; i++) f.frame(kShop, 230, true);
  auto settled = ui::UICollectionHolder::getEntityForID(f.h.find("card_B")->id);
  const float left = settled.asE().has<HasUIModifiers>()
                         ? settled.asE().get<HasUIModifiers>().translate_y
                         : 0.f;
  CHECK_APPROX(left, 0.f);
  f.frame(kShop, 230, false);
}

TEST(the_gap_grows_when_it_opens_in_another_group) {
  Env &f = env();
  f.reset();
  f.pick_up(kShop, 48);
  f.frame(kShop, 48, true);
  CHECK_APPROX(f.state->spacer_progress, 1.f); // home gap starts full
  f.frame(kLoot, 48, true);                    // hover loot
  f.frame(kLoot, 48, true);                    // layout reserves a growing gap
  auto spacer = find_drag_tagged(DragTag::Spacer);
  CHECK(spacer.valid());
  const float growing = spacer.asE().get<UIComponent>().rect().height;
  CHECK(growing > 0.f);
  CHECK(growing < 56.f);
  for (int i = 0; i < 120; i++) f.frame(kLoot, 48, true);
  CHECK_APPROX(find_drag_tagged(DragTag::Spacer)
                   .asE()
                   .get<UIComponent>()
                   .rect()
                   .height,
               56.f);
  const EntityID card = f.h.find("card_A")->id;
  f.drag_to(kLoot, 230, 10); // let go well away from the gap
  f.frame(kLoot, 230, false);
  f.frame(kLoot, 230, false); // the model moves A into loot on this build
  // mk_item: the card in the other group is the same entity, hidden while
  // its preview flies. mk() hashed the parent, so this used to be a blank
  // preview next to a fully painted card.
  CHECK(f.h.find("card_A")->id == card);
  CHECK(f.h.find("card_A")->parent == f.h.find("loot")->id);
  CHECK(ui::UICollectionHolder::getEntityForID(card)
            .asE()
            .get<HasOpacity>()
            .value == 0.f);
  f.run_until_settled();
  CHECK(f.model["loot"].size() == 2);
}

TEST(a_dropped_card_flies_into_the_gap_while_the_model_reorders) {
  Env &f = env();
  f.reset();
  f.pick_up(kShop, 48);
  f.drag_to(kShop, 230, 20);
  f.frame(kShop, 230, true);
  f.frame(kShop, 230, false);
  CHECK(f.state->settling);
  CHECK(f.preview() != nullptr);
  // The screen reorders on the next build. The item is back in layout, but
  // only the preview paints until it arrives.
  f.frame(kShop, 230, false);
  CHECK(f.model["shop"] == std::vector<std::string>({"B", "C", "D", "A"}));
  auto item = ui::UICollectionHolder::getEntityForID(f.h.find("card_A")->id);
  CHECK(!f.h.find("card_A")->should_hide);
  CHECK(item.asE().get<HasOpacity>().value == 0.f);
  const int frames = f.run_until_settled();
  CHECK(frames > 2);
  CHECK(frames < 120);
  CHECK(!f.state->settling);
  CHECK(!find_drag_tagged(DragTag::Overlay).valid());
  f.frame(kShop, 230, false);
  auto landed = ui::UICollectionHolder::getEntityForID(f.h.find("card_A")->id);
  CHECK(landed.asE().get<HasOpacity>().value == 1.f);
}

TEST(a_throw_carries_into_the_settle_before_it_lands) {
  Env &f = env();
  f.reset();
  f.pick_up(kShop, 48);
  f.drag_to(kShop, 235, 6); // thrown down the list, still moving at release
  f.frame(kShop, 235, false);
  CHECK(f.state->settling);
  CHECK(f.state->settle_velocity.y > 400.f);
  const float released = f.state->settle_pos.y;
  float furthest = released;
  for (int i = 0; i < 20 && f.state->settling; i++) {
    f.frame(kShop, 235, false);
    furthest = std::max(furthest, f.state->settle_pos.y);
  }
  // The gap is above where the pointer let go, and it still travelled down
  // first. Starting the spring from rest would have gone straight up.
  CHECK(furthest > released + 4.f);
  f.run_until_settled();
  CHECK(f.model["shop"] == std::vector<std::string>({"B", "C", "D", "A"}));
  CHECK(!find_drag_tagged(DragTag::Overlay).valid());

  // A refused drop comes home off the same spring.
  f.reset();
  f.pick_up(kShop, 48);
  f.drag_to(kVault, 48, 16);
  CHECK(f.state->drop_blocked);
  f.frame(kVault, 48, false);
  CHECK(f.state->settling);
  f.run_until_settled();
  CHECK(f.model["shop"] == std::vector<std::string>({"A", "B", "C", "D"}));
}

TEST(escape_springs_home) {
  Env &f = env();
  f.reset();
  f.pick_up(kShop, 48);
  f.drag_to(kShop + 120, 200, 12);
  f.h.context().last_action = TestInputAction::MenuBack;
  f.frame(f.px, f.py, true);
  CHECK(!f.state->dragging);
  CHECK(f.state->settling);
  CHECK(f.state->events.empty());
  f.run_until_settled();
  CHECK(f.model["shop"] == std::vector<std::string>({"A", "B", "C", "D"}));
}

TEST(reduced_motion_and_no_opt_in_both_keep_the_old_drag) {
  for (bool reduced : {true, false}) {
    Env &f = env();
    f.reset(false, reduced); // reduced case opts in, the other does not
    if (reduced) motion::set_reduced(true);
    f.pick_up(kShop, 48);
    f.drag_to(kShop, 230, 6);
    f.frame(kShop, 230, true);
    CHECK(f.preview()->scale == 1.f);
    CHECK(f.preview()->rotation == 0.f);
    CHECK(f.state->glides.empty());
    f.frame(kShop, 230, false);
    CHECK(!f.state->settling);
    f.frame(kShop, 230, false);
    CHECK(f.model["shop"] == std::vector<std::string>({"B", "C", "D", "A"}));
  }
  motion::set_reduced(false);
}

TEST(tabs_drag_to_reorder_and_out_of_the_strip) {
  Env &f = env();
  f.reset(true);
  f.pick_up(100, 44);          // main.cpp
  f.drag_to(620, 44, 24);
  f.frame(620, 44, true);
  f.frame(620, 44, false);
  CHECK(f.state->settling);
  f.run_until_settled();
  CHECK(f.tabs == std::vector<std::string>(
                      {"ui.cpp", "notes.md", "build.log", "main.cpp"}));

  // Out of the strip: the workspace decides what that means.
  f.reset(true);
  f.pick_up(100, 44);
  f.drag_to(300, 320, 16);
  f.frame(300, 320, false);
  CHECK(f.state->drag_outs.size() == 1);
  if (f.state->drag_outs.size() == 1) {
    CHECK(f.state->drag_outs[0].source_index == 0);
    CHECK(f.state->drag_outs[0].source_group_id.rfind("tabs:", 0) == 0);
    CHECK(f.state->drag_outs[0].release_rect.y > 200);
  }
  CHECK(f.tabs.size() == 4); // nothing reordered behind the screen's back
}

int main() { return ui_test::run_registered_tests("drag motion tests"); }
