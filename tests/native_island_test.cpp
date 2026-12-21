// native_island_test.cpp
// The library's half of a native island, with no platform in it: the
// rect layout resolved, the clip around it, what painted after it and
// covers part of it, its name in capture and accessibility, and focus.
// The views themselves are native_island_macos_test.

#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/native_island.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

int fake_web = 0;
int fake_video = 0;

ComponentConfig positioned(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true);
}

bool rect_is(RectangleType r, float x, float y, float w, float h) {
  return std::fabs(r.x - x) < 1 && std::fabs(r.y - y) < 1 &&
         std::fabs(r.width - w) < 1 && std::fabs(r.height - h) < 1;
}

} // namespace

TEST(an_island_is_a_node_with_a_rect_a_name_and_a_tab_stop) {
  ImmTestHarness h;
  auto pane = native_view(h.context(), mk(h.root(), 0),
                          positioned(200, 80, 400, 300),
                          {.view = &fake_web, .name = "web_pane"});
  h.layout_only();
  const auto &islands = native_islands::publish(h.context());
  CHECK(islands.size() == 1);
  const native_islands::Resolved *web = native_islands::find("web_pane");
  CHECK(web != nullptr);
  if (!web)
    return;
  CHECK(rect_is(web->rect, 200, 80, 400, 300));
  CHECK(rect_is(web->visible_rect, 200, 80, 400, 300));
  CHECK(web->visible && !web->covered());
  CHECK(web->view == &fake_web);
  CHECK(web->entity == pane.ent().id);
  // Named where a harness and a screen reader already look.
  CHECK(h.find("web_pane") != nullptr);
  CHECK(pane.ent().has<HasAccessibility>());
  CHECK(pane.ent().get<HasAccessibility>().name == "web_pane");
  CHECK(!pane.ent().has<DoesNotTakeFocus>());
  CHECK(!pane.ent().get<UIComponent>().skip_when_tabbing);

  // And in the capture, attributed to the widget that owns it, so a test
  // reading draw calls sees the pane the GPU never drew.
  capture::enable();
  capture::clear();
  native_islands::publish(h.context());
  bool recorded = false;
  for (const auto &call : capture::calls())
    recorded = recorded || (call.op == "native_island" &&
                            call.text == "web_pane" &&
                            call.entity_id == pane.ent().id);
  CHECK(recorded);
  capture::disable();
}

TEST(clip_and_the_window_decide_what_is_on_screen) {
  ImmTestHarness h;
  auto scroller = div(h.context(), mk(h.root(), 0),
                      positioned(100, 100, 300, 200)
                          .with_overflow(Overflow::Hidden)
                          .with_transparent_bg());
  native_view(h.context(), mk(scroller.ent(), 0), positioned(50, 150, 400, 300),
              {.view = &fake_web, .name = "clipped"});
  h.layout_only();
  native_islands::publish(h.context());
  const native_islands::Resolved *island = native_islands::find("clipped");
  CHECK(island != nullptr);
  if (!island)
    return;
  CHECK(island->clip.has_value());
  // The node is where layout put it; what is on screen is the part the
  // scroller shows. An adapter needs both: one to place the view, one to
  // clip it to.
  CHECK(island->visible_rect.width < island->rect.width);
  CHECK(island->visible_rect.height < island->rect.height);
  CHECK(island->visible_rect.x >= 100 && island->visible_rect.y >= 100);
  CHECK(island->visible_rect.x + island->visible_rect.width <= 401);
  CHECK(island->visible_rect.y + island->visible_rect.height <= 301);

  // Off the window entirely is not visible, however well laid out.
  ImmTestHarness off;
  native_view(off.context(), mk(off.root(), 0), positioned(900, 40, 300, 200),
              {.view = &fake_web, .name = "offscreen"});
  off.layout_only();
  native_islands::publish(off.context());
  const native_islands::Resolved *gone = native_islands::find("offscreen");
  CHECK(gone != nullptr && !gone->visible);
}

TEST(what_painted_after_it_covers_it) {
  ImmTestHarness h;
  // Ground the island sits on, an island, a transparent sibling over it,
  // a label over it, and a popover over one corner.
  auto ground = div(h.context(), mk(h.root(), 0),
                    positioned(0, 0, 800, 600)
                        .with_custom_background(Color{20, 20, 30, 255})
                        .with_debug_name("ground"));
  native_view(h.context(), mk(ground.ent(), 0), positioned(200, 100, 400, 300),
              {.view = &fake_web, .name = "web"});
  div(h.context(), mk(h.root(), 1),
      positioned(200, 100, 400, 300).with_transparent_bg().with_debug_name(
          "air"));
  div(h.context(), mk(h.root(), 2),
      positioned(480, 60, 220, 140)
          .with_custom_background(Color{40, 44, 60, 255})
          .with_render_layer(10)
          .with_debug_name("popover"));
  h.layout_only();
  native_islands::publish(h.context());
  const native_islands::Resolved *web = native_islands::find("web");
  CHECK(web != nullptr);
  if (!web)
    return;
  // Not the ancestor it sits on, not the transparent box, and exactly
  // the popover's overlap rather than the popover.
  CHECK(web->occluders.size() == 1);
  if (web->occluders.size() == 1) {
    CHECK(web->occluders[0].name == "popover");
    CHECK(web->occluders[0].layer == 10);
    CHECK(rect_is(web->occluders[0].rect, 480, 100, 120, 100));
  }
  CHECK(web->covered() && web->visible);

  // A sibling later in the same layer covers it too. Layers alone would
  // have said nothing was in front.
  ImmTestHarness same;
  native_view(same.context(), mk(same.root(), 0), positioned(100, 100, 300, 200),
              {.view = &fake_web, .name = "web"});
  div(same.context(), mk(same.root(), 1),
      positioned(300, 200, 200, 200)
          .with_custom_background(Color{60, 60, 80, 200})
          .with_debug_name("card"));
  same.layout_only();
  native_islands::publish(same.context());
  const native_islands::Resolved *covered = native_islands::find("web");
  CHECK(covered != nullptr && covered->occluders.size() == 1);
  if (covered && covered->occluders.size() == 1)
    CHECK(covered->occluders[0].name == "card");

  // And one painted before it does not, translucent or not.
  ImmTestHarness before;
  div(before.context(), mk(before.root(), 0),
      positioned(300, 200, 200, 200)
          .with_custom_background(Color{60, 60, 80, 255})
          .with_debug_name("under"));
  native_view(before.context(), mk(before.root(), 1),
              positioned(100, 100, 300, 200),
              {.view = &fake_web, .name = "web"});
  before.layout_only();
  native_islands::publish(before.context());
  const native_islands::Resolved *clear = native_islands::find("web");
  CHECK(clear != nullptr && !clear->covered());
}

TEST(focus_and_hiding_and_two_islands) {
  ImmTestHarness h;
  auto web = native_view(h.context(), mk(h.root(), 0),
                         positioned(40, 40, 300, 200),
                         {.view = &fake_web, .name = "web"});
  native_view(h.context(), mk(h.root(), 1), positioned(400, 40, 300, 200),
              {.view = &fake_video, .name = "video"});
  h.layout_only();
  h.context().focus_id = web.ent().id;
  native_islands::publish(h.context());
  CHECK(native_islands::resolved().size() == 2);
  CHECK(native_islands::find("web")->focused);
  CHECK(!native_islands::find("video")->focused);

  // Focus moves in the tree and the snapshot says so, which is what an
  // adapter gives the first responder back on.
  h.context().focus_id = h.context().ROOT;
  native_islands::publish(h.context());
  CHECK(!native_islands::find("web")->focused);

  web.ent().get<UIComponent>().should_hide = true;
  native_islands::publish(h.context());
  CHECK(!native_islands::find("web")->visible);
  CHECK(native_islands::find("video")->visible);

  // A frame that built no islands publishes none, so an adapter detaches
  // what went away rather than leaving a page floating over a new screen.
  ImmTestHarness empty;
  div(empty.context(), mk(empty.root(), 0), positioned(0, 0, 100, 100));
  empty.layout_only();
  CHECK(native_islands::publish(empty.context()).empty());
}

int main() { return ui_test::run_registered_tests("native_island_test"); }
