// Named drag groups, accept lists, drag-out, and the rects a drop carries.
//
// Every case drives real pointer frames through the real pipeline: the screen
// rebuilds, pre-layout hides the dragged card and inserts a spacer, layout
// runs, then post-layout reads the pointer. The card has children, so the
// preview case also pins down that the whole subtree is what follows the
// pointer rather than a flat copy of its label and colour.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

// A card keeps its entity when the model reorders, which is what lets a
// drop animate the item instead of whatever moved into its index.
int item_id(const std::string &s) {
  return (int)(std::hash<std::string>{}(s) & 0x3fffffff);
}

struct Env {
  ImmTestHarness h;
  DragGroupState *state = nullptr;
  HandleDragGroupsPreLayout<TestInputAction> pre;
  HandleDragGroupsPostLayout<TestInputAction> post;
  // shop takes its own cards and loot; loot takes only its own; vault takes
  // nothing at all.
  std::map<std::string, std::vector<std::string>> model;
  std::map<std::string, EntityID> groups;

  Env() {
    EntityHelper::registerSingleton<UIContext<TestInputAction>>(
        h.context_entity());
    Entity &e = EntityHelper::createPermanentEntity();
    state = &e.addComponent<DragGroupState>();
    EntityHelper::registerSingleton<DragGroupState>(e);
  }

  void reset() {
    post.clear_all_drag_tags(state);
    imm::clear_existing_ui_elements();
    h.coll.cleanup();
    h.coll.merge_entity_arrays();
    state->reset_drag();
    state->events.clear();
    state->drag_outs.clear();
    model = {{"shop", {"Sword", "Shield"}},
             {"loot", {"Gem", "Coin"}},
             {"vault", {"Crown"}}};
    groups.clear();
  }

  void build() {
    h.begin_frame();
    h.context().render_cmds.clear();
    struct Column { const char *name; float x; };
    int c = 0;
    for (auto col : {Column{"shop", 20}, Column{"loot", 280},
                     Column{"vault", 540}}) {
      auto cfg = ComponentConfig{}
                     .with_size({pixels(220), pixels(240)})
                     .with_absolute_position(col.x, 20)
                     .with_flex_direction(FlexDirection::Column)
                     .with_drag_group_id(col.name)
                     .with_debug_name(col.name);
      if (std::string(col.name) == "shop")
        cfg.with_drag_accept_from({"shop", "loot"});
      else if (std::string(col.name) == "loot")
        cfg.with_drag_accept_from({"loot"});
      else
        cfg.with_drag_accept_from(std::vector<std::string>{});
      auto group = div(h.context(), mk(h.root(), c++), cfg);
      groups[col.name] = group.id();
      for (auto &item : model[col.name]) {
        auto card = div(h.context(), mk(group.ent(), item_id(item)),
                        ComponentConfig{}
                            .with_size({pixels(200), pixels(56)})
                            .with_flex_direction(FlexDirection::Column)
                            .with_custom_background({31, 82, 133, 255})
                            .with_debug_name("card_" + item));
        div(h.context(), mk(card.ent(), 0),
            ComponentConfig{}
                .with_size({pixels(160), pixels(28)})
                .with_label(item)
                .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
        div(h.context(), mk(card.ent(), 1),
            ComponentConfig{}
                .with_size({pixels(80), pixels(20)})
                .with_custom_background({130, 43, 78, 255})
                .with_label(item + " badge")
                .with_font(UIComponent::DEFAULT_FONT, pixels(12)));
      }
    }
  }

  // One frame at a fixed dt, pointer where the caller puts it.
  void frame(float x, float y, bool down, bool just = false, float dt = 1.f / 60.f) {
    build();
    pre.once(dt);
    h.layout_only();
    h.context().mouse.pos = {x, y};
    h.context().mouse.left_down = down;
    h.context().mouse.just_pressed = just;
    h.context().mouse.press_moved = down && !just;
    post.once(dt);
    h.coll.merge_entity_arrays();
  }

  void pick_up(float x, float y) {
    frame(x, y, true, true);   // press: armed, nothing hidden yet
    CHECK(!state->dragging);
    frame(x + 12, y + 12, true); // past the threshold
    CHECK(state->dragging);
  }

  bool spacer_in(const std::string &name) {
    auto opt = ui::UICollectionHolder::getEntityForID(groups[name]);
    if (!opt.has_value()) return false;
    for (auto id : opt.asE().get<UIComponent>().children) {
      auto child = ui::UICollectionHolder::getEntityForID(id);
      if (child.has_value() && child.asE().hasTag(DragTag::Spacer))
        return true;
    }
    return false;
  }

  void consume() {
    for (auto &e : state->events) {
      auto &from = model[e.source_group_id];
      std::string moved = from[static_cast<size_t>(e.source_index)];
      from.erase(from.begin() + e.source_index);
      auto &to = model[e.target_group_id];
      to.insert(to.begin() + std::min(e.target_index, (int)to.size()), moved);
    }
    state->events.clear();
  }
};
Env &env() { static Env e; return e; }

// Column centres, and a y inside the first card.
constexpr float kShop = 130, kLoot = 390, kVault = 650, kTop = 48;

} // namespace

TEST(a_group_that_refuses_the_item_shows_no_gap_and_cancels) {
  Env &f = env();
  f.reset();
  f.frame(0, 0, false);
  f.pick_up(kShop, kTop);          // Sword, out of shop
  f.frame(kLoot, kTop, true);      // loot takes only loot
  CHECK(f.state->drop_blocked);
  CHECK(!find_drag_tagged(DragTag::HoverGroup).valid());
  f.frame(kLoot, kTop, true);      // layout has now run with that hover
  CHECK(!f.spacer_in("loot"));
  CHECK(!f.spacer_in("shop"));
  f.frame(kLoot, kTop, false);
  CHECK(f.state->events.empty());
  CHECK(f.state->drag_outs.empty());
  CHECK(!f.state->dragging);
  f.consume();
  CHECK(f.model["shop"] == std::vector<std::string>({"Sword", "Shield"}));
  CHECK(f.model["loot"] == std::vector<std::string>({"Gem", "Coin"}));
}

TEST(an_accepted_cross_group_drop_carries_names_and_rects) {
  Env &f = env();
  f.reset();
  f.frame(0, 0, false);
  const auto gem = f.h.find("card_Gem")->rect();
  f.pick_up(kLoot, kTop);              // Gem, out of loot
  f.frame(kShop, 200, true);           // shop accepts loot; bottom of the list
  CHECK(!f.state->drop_blocked);
  f.frame(kShop, 200, true);
  CHECK(f.spacer_in("shop"));
  f.frame(kShop, 200, false);
  CHECK(f.state->events.size() == 1);
  if (f.state->events.size() == 1) {
    const auto &e = f.state->events[0];
    CHECK(e.source_group_id == "loot");
    CHECK(e.target_group_id == "shop");
    CHECK(e.source_index == 0);
    CHECK(e.target_index == 2);
    CHECK_APPROX(e.source_rect.x, gem.x);
    CHECK_APPROX(e.source_rect.y, gem.y);
    CHECK_APPROX(e.source_rect.width, gem.width);
    // Pressed 110px into a 200px card at x=280, let go at x=130.
    CHECK_APPROX(e.release_rect.x, kShop - (kLoot - gem.x));
    CHECK_APPROX(e.release_rect.width, gem.width);
    // The gap it landed in is in shop, below Shield, not where the pointer was.
    CHECK(e.target_rect.x < 240);
    CHECK(e.target_rect.y > 100);
    CHECK_APPROX(e.target_rect.height, gem.height);
  }
  f.consume();
  CHECK(f.model["shop"] == std::vector<std::string>({"Sword", "Shield", "Gem"}));
  CHECK(f.model["loot"] == std::vector<std::string>({"Coin"}));
}

TEST(an_empty_accept_list_will_not_even_reorder_itself) {
  Env &f = env();
  f.reset();
  f.frame(0, 0, false);
  f.pick_up(kVault, kTop);
  f.frame(kVault, 200, true);
  CHECK(f.state->drop_blocked);
  f.frame(kVault, 200, true);
  CHECK(!f.spacer_in("vault"));
  f.frame(kVault, 200, false);
  CHECK(f.state->events.empty());
  CHECK(f.model["vault"] == std::vector<std::string>({"Crown"}));
}

TEST(releasing_outside_every_group_is_a_drag_out_not_a_reorder) {
  Env &f = env();
  f.reset();
  f.frame(0, 0, false);
  f.pick_up(kShop, kTop);
  f.frame(400, 520, true);
  CHECK(f.state->pointer_outside);
  f.frame(400, 520, false);
  CHECK(f.state->events.empty());
  CHECK(f.state->drag_outs.size() == 1);
  if (f.state->drag_outs.size() == 1) {
    const auto &e = f.state->drag_outs[0];
    CHECK(e.source_group_id == "shop");
    CHECK(e.target_group == -1 && e.target_index == -1);
    CHECK(e.release_rect.y > 400);
    CHECK_APPROX(e.target_rect.x, e.source_rect.x); // home is the fallback
  }
}

TEST(the_preview_is_the_whole_card_children_included) {
  Env &f = env();
  f.reset();
  f.frame(0, 0, false);
  f.pick_up(kShop, kTop);
  f.frame(400, 400, true);
  auto overlay = find_drag_tagged(DragTag::Overlay);
  CHECK(overlay.valid());
  if (!overlay.valid()) return;
  // Nothing was cloned: the overlay has no label and no children, it points
  // at the card, and the renderer draws that subtree where the overlay is.
  CHECK(overlay.asE().has<HasDragPreview>());
  CHECK(!overlay.asE().has<HasLabel>());
  CHECK(overlay.asE().get<UIComponent>().children.empty());
  f.h.context().render_cmds.clear();
  f.h.context().render_cmds.push_back({overlay.asE().id, 1000});
  clear_draw_calls();
  RenderImm<TestInputAction>{}.for_each_with_derived(
      f.h.root(), f.h.context(), *f.h.render_font(), 0.f);
  std::vector<std::string> texts;
  for (auto &c : draw_calls())
    if (!c.text.empty()) texts.push_back(c.text);
  CHECK(std::find(texts.begin(), texts.end(), "Sword") != texts.end());
  CHECK(std::find(texts.begin(), texts.end(), "Sword badge") != texts.end());
  bool badge_paint = false;
  for (auto &c : draw_calls())
    if (c.color.r == 130 && c.color.g == 43) badge_paint = true;
  CHECK(badge_paint);
  // And it painted under the pointer, not back in shop.
  bool under_pointer = false;
  for (auto &c : draw_calls())
    if (c.text == "Sword" && c.rect.y > 300) under_pointer = true;
  CHECK(under_pointer);
}

TEST(turning_a_group_off_stops_its_children_dragging) {
  Env &f = env();
  f.reset();
  f.frame(0, 0, false);
  // The same call site, now without the drag config.
  f.h.begin_frame();
  auto group = div(f.h.context(), mk(f.h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(220), pixels(240)})
                       .with_absolute_position(20, 20));
  div(f.h.context(), mk(group.ent(), item_id("Sword")),
      ComponentConfig{}.with_size({pixels(200), pixels(56)}));
  f.h.layout_only();
  CHECK(!group.ent().hasTag(DragTag::Group));
  CHECK(!group.ent().has<HasDragGroup>());
  f.h.context().mouse.pos = {kShop, kTop};
  f.h.context().mouse.left_down = true;
  f.h.context().mouse.just_pressed = true;
  f.h.context().mouse.press_moved = false;
  f.post.once(1.f / 60.f);
  CHECK(!f.state->armed);
}

TEST(unnamed_groups_still_take_everything) {
  // The accept rule on its own, for a group tagged by hand.
  Entity source, target;
  CHECK(drag_group_accepts(source, target));
  target.addComponent<HasDragGroup>();
  CHECK(drag_group_accepts(source, target));
  target.get<HasDragGroup>().accept_from = std::vector<std::string>{"loot"};
  CHECK(!drag_group_accepts(source, target)); // unnamed source cannot match
  source.addComponent<HasDragGroup>().id = "loot";
  CHECK(drag_group_accepts(source, target));
}

int main() { return ui_test::run_registered_tests("drag group tests"); }
