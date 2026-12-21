// resolved_tree_test.cpp -- hanabi #74 remainder.
//
// Walking the tree after layout already worked, and setup_test pins it.
// What didn't work is the app's own build pass, which runs after
// ClearUIComponentChildren has emptied every children list: a parent
// printed a real rect and then turned out to contain nothing. These read
// the previous frame's structure during the next frame's build, beside
// the rects that always survived.
#include "ui_test_harness.h"

#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
ComponentConfig box(const char *name, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_debug_name(name);
}

EntityID id_of(ImmTestHarness &h, const char *name) {
  UIComponent *cmp = h.find(name);
  return cmp ? cmp->id : -1;
}

RectangleType rect_of(EntityID id) {
  return UICollectionHolder::getEntityForID(id).asE().get<UIComponent>().rect();
}
} // namespace

TEST(previous_tree_is_readable_while_building_the_next_one) {
  ImmTestHarness h;
  // One call site per widget, the way an app builds it: mk() hashes the
  // source location, so a second spelling of the panel would be a second
  // panel and the test would be measuring nothing.
  Entity *panel = nullptr;
  const auto emit_panel = [&] {
    panel = &div(h.context(), mk(h.root(), 0), box("turn", 300, 200)).ent();
  };
  const auto emit_meta = [&] {
    div(h.context(), mk(*panel, 0), box("meta_row", 100, 20));
  };
  const auto emit_body = [&](bool children) {
    auto body = div(h.context(), mk(*panel, 1), box("body", 100, 60));
    if (!children) return;
    div(h.context(), mk(body.ent(), 0), box("body_first", 50, 10));
    div(h.context(), mk(body.ent(), 1), box("body_second", 50, 15));
  };
  const auto emit_footer = [&] {
    div(h.context(), mk(*panel, 2), box("footer", 100, 40));
  };

  h.begin_frame();
  emit_panel();
  emit_meta();
  emit_body(true);
  emit_footer();
  h.layout_only();

  const EntityID root = h.root().id;
  const EntityID turn = id_of(h, "turn");
  const EntityID meta = id_of(h, "meta_row");
  const EntityID body_id = id_of(h, "body");
  const EntityID first = id_of(h, "body_first");
  const EntityID second = id_of(h, "body_second");
  const EntityID footer = id_of(h, "footer");
  CHECK(turn >= 0 && meta >= 0 && body_id >= 0 && footer >= 0);
  const RectangleType meta_rect = rect_of(meta);
  const RectangleType body_rect = rect_of(body_id);
  const RectangleType turn_rect = rect_of(turn);

  // Frame 2. The clear has run and nothing has been built yet, which is
  // exactly where the probe in the entry printed an empty loop.
  h.begin_frame();
  CHECK(UICollectionHolder::getEntityForID(turn)
            .asE()
            .get<UIComponent>()
            .children.empty());
  CHECK(resolved_children(turn) ==
        (std::vector<EntityID>{meta, body_id, footer}));
  CHECK(resolved_children(body_id) == (std::vector<EntityID>{first, second}));
  CHECK(resolved_children(root) == (std::vector<EntityID>{turn}));
  CHECK(resolved_children(meta).empty());
  CHECK(resolved_parent(first) == body_id);
  CHECK(resolved_parent(meta) == turn);
  CHECK(resolved_parent(turn) == root);
  CHECK(!resolved_parent(root).has_value());

  // Beside the rects, which is the whole point: sum the children and see
  // which one disagrees with the parent.
  CHECK_APPROX(rect_of(meta).y, meta_rect.y);
  CHECK_APPROX(rect_of(meta).height, 20.f);
  CHECK_APPROX(rect_of(body_id).y, body_rect.y);
  CHECK_APPROX(rect_of(body_id).height, 60.f);
  CHECK_APPROX(rect_of(turn).height, turn_rect.height);
  float children_height = 0.f;
  for (EntityID child : resolved_children(turn))
    children_height += rect_of(child).height;
  CHECK_APPROX(children_height, 120.f);

  // Still frame 1's tree while frame 2 is half built in a different order
  // and without the footer. A snapshot that tracked the live lists would
  // change under the reader here.
  emit_panel();
  emit_body(false);
  CHECK(resolved_children(turn) ==
        (std::vector<EntityID>{meta, body_id, footer}));
  emit_meta();
  h.layout_only();
  CHECK(resolved_children(turn) ==
        (std::vector<EntityID>{meta, body_id, footer}));

  // Frame 3 sees frame 2: the new order, and no footer or grandchildren.
  h.begin_frame();
  CHECK(resolved_children(turn) == (std::vector<EntityID>{body_id, meta}));
  CHECK(resolved_children(body_id).empty());
  CHECK(!resolved_parent(footer).has_value());
  CHECK(!resolved_parent(first).has_value());
}

TEST(retired_child_does_not_come_back_as_the_widget_that_reused_its_id) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0), box("panel", 300, 200));
  div(h.context(), mk(panel.ent(), 0), box("kept", 100, 20));
  auto doomed = div(h.context(), mk(panel.ent(), 1), box("doomed", 100, 20));
  h.layout_only();
  const EntityID panel_id = id_of(h, "panel");
  const EntityID kept = id_of(h, "kept");
  const EntityID doomed_id = doomed.ent().id;

  h.begin_frame();
  CHECK(resolved_children(panel_id) ==
        (std::vector<EntityID>{kept, doomed_id}));

  // Marked but not yet collected, which is the state retirement leaves a
  // widget in for the rest of the frame.
  UICollectionHolder::getEntityForID(doomed_id).asE().cleanup = true;
  CHECK(resolved_children(panel_id) == (std::vector<EntityID>{kept}));
  CHECK(!resolved_parent(doomed_id).has_value());

  h.coll.cleanup();
  Entity &fresh = h.coll.createEntity();
  fresh.addComponent<UIComponent>(fresh.id);
  h.coll.merge_entity_arrays();
  // Ids come off a free list, so this really is the same number again. If
  // that ever stops being true the handle check below goes quiet rather
  // than red, so say it out loud.
  CHECK(fresh.id == doomed_id);
  CHECK(resolved_children(panel_id) == (std::vector<EntityID>{kept}));
  CHECK(resolved_children(fresh.id).empty());
  CHECK(!resolved_parent(fresh.id).has_value());
}

TEST(dormant_widgets_and_unknown_ids_have_no_tree) {
  ImmTestHarness h;
  const auto emit_panel = [&] {
    return div(h.context(), mk(h.root(), 0), box("panel", 300, 200));
  };
  h.begin_frame();
  auto panel = emit_panel();
  div(h.context(), mk(panel.ent(), 0), box("row", 100, 20));
  h.layout_only();
  const EntityID panel_id = id_of(h, "panel");
  const EntityID row = id_of(h, "row");

  // Built without the row. The row is still live and still carries the
  // parent it was created under, so only the epoch can tell that the
  // parent it remembers belongs to an older tree.
  h.begin_frame();
  emit_panel();
  h.layout_only();
  h.begin_frame();
  CHECK(resolved_children(panel_id).empty());
  CHECK(!resolved_parent(row).has_value());

  CHECK(resolved_children(-1).empty());
  CHECK(!resolved_parent(-1).has_value());
  CHECK(resolved_children(999999).empty());
  CHECK(!resolved_parent(999999).has_value());
  Entity &bare = h.coll.createEntity();
  h.coll.merge_entity_arrays();
  CHECK(resolved_children(bare.id).empty());
  CHECK(!resolved_parent(bare.id).has_value());
}

int main() { return ui_test::run_registered_tests("resolved tree"); }
