// The promoted Trellis workspace: its tree on its own, then real pointer
// sequences through render(), which is where the drag model lives.
//
// The unit cases came with the donor (wm_afterhours bbcd09d8,
// tests/dock_workspace_test.cpp), minus the gallery-launcher geometry that
// did not make the trip. The pointer cases are new, because upstream the
// Trellis e2e scripts that used to cover dragging are not here.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/dock_workspace/dock_e2e.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;
using Ctx = UIContext<TestInputAction>;

namespace {
struct Env {
  ImmTestHarness h;
  dock::Workspace<Ctx> ws;
  float px = 0, py = 0;
  static constexpr RectangleType kArea{0, 0, 800, 600};

  void reset() {
    motion::set_reduced(false);
    imm::clear_existing_ui_elements();
    h.coll.cleanup();
    h.coll.merge_entity_arrays();
    ws = dock::Workspace<Ctx>();
    for (auto [id, title] : {std::pair{"files", "Files"},
                             {"editor", "Editor"}, {"notes", "Notes"},
                             {"build", "Build"}}) {
      std::string name = title;
      ws.defs[id] = {.title = title,
                     .color = Color{70, 100, 160, 255},
                     .draw = [name](Ctx &ctx, Entity &parent,
                                    RectangleType content, float) {
                       div(ctx, mk(parent, 0),
                           ComponentConfig{}
                               .with_size({pixels(content.width),
                                           pixels(30)})
                               .with_label(name + " body")
                               .with_debug_name(name + "_body"));
                     },
                     .min_w = 120.f,
                     .min_h = 90.f};
    }
    using dock::Node;
    ws.doc.root =
        Node::splitv(false, {0.3f, 0.7f}, Node::leaf("files"),
                     Node::tabs({"editor", "notes", "build"}, 0));
    frame(0, 0, false);
  }

  void frame(float x, float y, bool down, bool just = false,
             bool released = false) {
    px = x;
    py = y;
    h.begin_frame();
    h.context().render_cmds.clear();
    auto &mouse = h.context().mouse;
    mouse.pos = {x, y};
    mouse.left_down = down;
    mouse.just_pressed = just;
    mouse.just_released = released;
    mouse.press_moved = down && !just;
    ws.render(h.context(), h.root(), kArea, 1.f / 60.f);
    h.layout_only(false, {800, 600});
    h.coll.merge_entity_arrays();
  }
  void drag_to(float x, float y, int frames = 12) {
    const float sx = px, sy = py;
    for (int i = 1; i <= frames; i++)
      frame(sx + (x - sx) * i / frames, sy + (y - sy) * i / frames, true);
  }
  void press(float x, float y) { frame(x, y, true, true); }
  void release() { frame(px, py, false, false, true); }

  // Aim at the strip the workspace itself hit-tests, rather than reproducing
  // its tab widths here and then agreeing with myself.
  Vector2Type tab_center(const std::string &active, const std::string &tab) {
    auto *host = ws.hosts.at(active);
    const RectangleType sr = ws.to_screen(kArea, ws.rects.at(active));
    for (auto &hit : ws.tab_strip_hits(host, sr, ws.cam_k(kArea), 34.f))
      if (hit.panel == tab)
        return {hit.rect.x + hit.rect.width / 2, hit.rect.y + hit.rect.height / 2};
    return {};
  }
  std::vector<std::string> editor_tabs() {
    auto *host = dock::find_host(ws.doc.root.get(), "editor");
    return host && host->kind == dock::Node::Kind::Tabs ? host->panels
                                                         : std::vector<std::string>{};
  }
};
Env &env() { static Env e; return e; }
} // namespace

TEST(the_tree_splits_tabs_and_serializes) {
  using dock::Node;
  dock::Doc doc;
  doc.root = Node::splitv(false, {0.5f, 0.5f}, Node::leaf("a"), Node::leaf("b"));
  CHECK(dock::serialize_doc(doc).rfind("H(", 0) == 0);
  CHECK(doc.root->contains("a") && doc.root->contains("b"));
  CHECK(dock::remove_panel_from(doc.root, "a"));
  CHECK(doc.root->kind == Node::Kind::Leaf);
  CHECK(dock::serialize_doc(doc) == "L(b)");

  auto tabs = Node::tabs({"a", "b", "c"}, 0);
  CHECK(dock::move_tab_to(*tabs, "c", 0));
  CHECK(tabs->panels[0] == "c" && tabs->active == 0);
  CHECK(dock::move_tab_to(*tabs, "c", 3));
  CHECK(tabs->panels[2] == "c" && tabs->active == 2);
  CHECK(dock::move_tab_to(*tabs, "b", 2)); // across its own centre: no move
  CHECK(tabs->panels[1] == "b");
  CHECK(!dock::move_tab_to(*tabs, "missing", 0));

  struct Dummy {};
  using Hits = std::vector<dock::Workspace<Dummy>::TabHit>;
  Hits hits{{"a", 0, {0, 0, 100, 26}}, {"b", 1, {104, 0, 80, 26}},
            {"c", 2, {188, 0, 90, 26}}};
  CHECK(dock::Workspace<Dummy>::tab_insertion_index(hits, 10.f) == 0);
  CHECK(dock::Workspace<Dummy>::tab_insertion_index(hits, 60.f) == 1);
  CHECK(dock::Workspace<Dummy>::tab_insertion_index(hits, 260.f) == 3);
  CHECK(dock::HEADER_CONTROLS_RESERVE == 80.f);
  CHECK(!dock::rects_intersect({0, 0, 10, 10}, {10, 0, 10, 10}));
}

TEST(reset_and_area_sync_keep_the_camera_honest) {
  struct Dummy {};
  dock::Workspace<Dummy> ws;
  ws.view = {100, 100, 640, 360};
  ws.view_target = ws.view;
  ws.history.push_back(ws.view);
  ws.hist_at = 0;
  ws.focused = "brush";
  ws.dragging = true;
  ws.drag_panel = "brush";
  ws.root_rect = {0, 0, 1256, 620};
  ws.reset_camera_history();
  CHECK(ws.view.x == 0.f && ws.view.width == 1256.f);
  CHECK(ws.history.empty() && ws.hist_at == -1);
  CHECK(ws.focused.empty() && !ws.dragging && ws.drag_panel.empty());

  // First render adopts the real area instead of the 1280x720 default the
  // app built its layout against, and later areas rescale the camera.
  dock::Workspace<Dummy> sized;
  sized.doc.floating = {{"gallery", {300, 380, 420, 260}}};
  sized.sync_root_to_area({12, 52, 1256, 620});
  CHECK(sized.root_rect.width == 1256.f && sized.view.width == 1256.f);
  CHECK(sized.doc.floating[0].rect.y == 360.f);
  sized.sync_root_to_area({12, 52, 628, 310});
  CHECK(sized.root_rect.width == 628.f && sized.view.width == 628.f);
  CHECK(sized.doc.floating[0].rect.width == 210.f);

  sized.drop_edge = 1;
  sized.drop_target = "canvas";
  CHECK(sized.drop_label() == "Split right onto canvas");
  sized.drop_edge = 5;
  sized.drop_target.clear();
  CHECK(sized.drop_label() == "Float");
  // The toolbar slides left of whatever the caller reserved, and otherwise
  // stays exactly where it was put.
  CHECK(dock::toolbar_x_ending_before(760, 1068, 452) == 604.f);
  CHECK(dock::toolbar_x_ending_before(
            760, std::numeric_limits<float>::max(), 452) == 760.f);
  CHECK(dock::toolbar_x_ending_before(10, 100, 452) == 0.f);
}

TEST(a_tab_drags_inside_its_strip) {
  Env &f = env();
  f.reset();
  const Vector2Type notes = f.tab_center("editor", "notes");
  const Vector2Type editor = f.tab_center("editor", "editor");
  f.press(notes.x, notes.y);
  f.drag_to(editor.x - 40, editor.y);
  CHECK(f.ws.dragging);
  CHECK(f.ws.drag_from_tab);
  CHECK(f.ws.drop_edge == 10); // reorder inside the source strip
  f.release();
  CHECK(f.editor_tabs() ==
        std::vector<std::string>({"notes", "editor", "build"}));
  CHECK(f.ws.focused == "notes");
}

TEST(a_tab_dragged_out_of_its_panel_floats) {
  Env &f = env();
  f.reset();
  const Vector2Type notes = f.tab_center("editor", "notes");
  f.press(notes.x, notes.y);
  f.drag_to(520, 330, 16); // the body of its own panel is no one's target
  CHECK(f.ws.drop_label() == "Float");
  f.release();
  CHECK(f.ws.is_floating("notes"));
  CHECK(f.editor_tabs() == std::vector<std::string>({"editor", "build"}));
  const auto &win = f.ws.doc.floating.back();
  CHECK(win.rect.x >= 0 && win.rect.x + win.rect.width <= 800);
}

TEST(a_panel_header_drags_to_a_split_and_escape_cancels) {
  Env &f = env();
  f.reset();
  const std::string before = dock::serialize_doc(f.ws.doc);
  f.press(90, 17); // files header
  f.drag_to(700, 300, 18); // right side of the editor panel
  CHECK(f.ws.dragging);
  CHECK(f.ws.drop_edge == 1);
  CHECK(f.ws.drop_target == "editor");
  f.release();
  CHECK(dock::serialize_doc(f.ws.doc) != before);
  CHECK(f.ws.doc.root->contains("files"));
  CHECK(f.ws.doc.root->contains("editor"));
  // Files now shares a split with the tab group rather than sitting beside it.
  CHECK(dock::serialize_doc(f.ws.doc).find("L(files)") >
        dock::serialize_doc(f.ws.doc).find("T"));

  f.reset();
  const std::string untouched = dock::serialize_doc(f.ws.doc);
  f.press(90, 17);
  f.drag_to(700, 300, 18);
  f.ws.escape_pressed = true;
  f.frame(f.px, f.py, true);
  CHECK(!f.ws.dragging);
  f.release();
  CHECK(dock::serialize_doc(f.ws.doc) == untouched);
}

TEST(a_divider_drags_and_the_camera_frames_a_panel) {
  Env &f = env();
  f.reset();
  CHECK(f.ws.dividers.size() == 1);
  const RectangleType d = f.ws.dividers[0].rect;
  const float files_before = f.ws.rects.at("files").width;
  f.press(d.x + d.width / 2, 300);
  f.drag_to(d.x + 140, 300, 12);
  f.release();
  f.frame(f.px, f.py, false);
  CHECK(f.ws.rects.at("files").width > files_before + 40);

  f.ws.frame_panel("editor");
  for (int i = 0; i < 90; i++) f.frame(0, 0, false);
  CHECK_APPROX(f.ws.view.width, f.ws.view_target.width);
  CHECK(f.ws.view.width < 800);
  f.ws.nav_back();
  // Reduced motion frames without flying there.
  motion::set_reduced(true);
  f.ws.frame_all();
  f.frame(0, 0, false);
  CHECK_APPROX(f.ws.view.width, 800.f);
  motion::set_reduced(false);
}

TEST(e2e_commands_drive_and_check_the_layout) {
  Env &f = env();
  f.reset();
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);
  SystemManager systems;
  dock::register_dock_commands(systems, f.ws);
  auto run = [&](std::string name, std::vector<std::string> args = {}) {
    collection.cleanup();
    Entity &e = collection.createEntity();
    auto &cmd = e.addComponent<testing::PendingE2ECommand>();
    cmd.name = std::move(name);
    cmd.args = std::move(args);
    collection.merge_entity_arrays();
    systems.run(1.f / 60.f);
    // Otherwise every later run re-dispatches this one and the handler warns
    // that something consumed it first.
    e.cleanup = true;
    return &cmd;
  };
  CHECK(run("dock_expect_panel", {"editor"})->is_consumed());
  CHECK(!run("dock_expect_panel", {"nope"})->is_consumed()); // retries
  CHECK(run("dock_expect_layout", {dock::serialize_doc(f.ws.doc)})->is_consumed());
  CHECK(run("dock_frame", {"editor"})->is_consumed());
  CHECK(f.ws.focused == "editor");
  CHECK(run("dock_expect_focused", {"editor"})->is_consumed());
  CHECK(run("dock_float", {"notes"})->is_consumed());
  CHECK(f.ws.is_floating("notes"));
  CHECK(run("dock_close", {"notes"})->is_consumed());
  CHECK(!f.ws.is_floating("notes"));
  auto *bad = run("dock_close", {"nope"});
  CHECK(bad->is_consumed());
  CHECK(bad->error_message.find("no panel") != std::string::npos);
  CHECK(run("dock_overview")->is_consumed());
  EntityHelper::set_default_collection(nullptr);
}

int main() { return ui_test::run_registered_tests("dock workspace tests"); }
