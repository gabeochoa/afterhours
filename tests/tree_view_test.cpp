#define AFTER_HOURS_ENABLE_E2E_TESTING

// tree_view_test.cpp
// Regression tests for the imm::tree_view widget.
//
// Covers: a default TreeViewConfig leaves get_id/get_label empty, and the
// widget used to invoke them unchecked, throwing std::bad_function_call
// mid-frame. It must log an error once and render nothing instead.

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/tree_view.h>
#include <afterhours/src/plugins/ui/utilities.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
std::string captured_errors;
void capture_error(const char *level, const char *message) {
  if (level && message &&
      std::string_view(level).find("ERROR") != std::string_view::npos) {
    captured_errors += message;
    captured_errors += '\n';
  }
}
} // namespace

// Missing required callbacks must not throw; the widget bails with an error.
TEST(tree_view_missing_callbacks_do_not_throw) {
  const std::vector<TreeNode<std::string>> roots = {{"root", {}, true}};

  for (int missing = 0; missing < 3; missing++) {
    ImmTestHarness h;
    TreeViewConfig<std::string> cfg;
    if (missing != 1)
      cfg.get_id = [](const std::string &s) { return s; };
    if (missing != 2)
      cfg.get_label = [](const std::string &s) { return s; };
    // missing==0 leaves both empty, 1 leaves get_id empty, 2 get_label.
    if (missing == 0)
      cfg.get_id = nullptr, cfg.get_label = nullptr;

    captured_errors.clear();
    const auto previous_sink = log_sink_fn;
    log_sink_fn = capture_error;
    bool threw = false;
    try {
      tree_view(h.context(), mk(h.root(), 0), roots, cfg);
      h.layout_only();
    } catch (...) {
      threw = true;
    }
    log_sink_fn = previous_sink;

    CHECK(!threw);
    if (missing == 0)
      CHECK(captured_errors.find("tree_view") != std::string::npos);
    CHECK(h.find("tree_row_label") == nullptr);
  }
}

// A complete config still renders rows.
TEST(tree_view_valid_config_renders_rows) {
  ImmTestHarness h;
  const std::vector<TreeNode<std::string>> roots = {{"root", {}, true}};
  TreeViewConfig<std::string> cfg;
  cfg.get_id = [](const std::string &s) { return s; };
  cfg.get_label = [](const std::string &s) { return s; };

  tree_view(h.context(), mk(h.root(), 0), roots, cfg);
  h.layout_only();

  UIComponent *label = h.find("tree_row_label");
  CHECK(label != nullptr);
  if (label) {
    auto ent = UICollectionHolder::getEntityForID(label->id);
    CHECK(ent->get<HasLabel>().label.find("root") != std::string::npos);
  }
}

TEST(tree_view_render_row_builds_each_visible_row) {
  ImmTestHarness h;
  const std::vector<TreeNode<std::string>> roots = {
      {"src", {{"main.cpp", {}, true}, {"util.h", {}, true}}, false},
      {"README", {}, true}};
  TreeViewConfig<std::string> cfg;
  cfg.get_id = [](const std::string &s) { return s; };
  cfg.get_label = [](const std::string &s) { return s; };

  std::vector<std::pair<std::string, TreeRowInfo>> seen;
  cfg.render_row = [&](Entity &row, const std::string &name,
                       const TreeRowInfo &info) {
    seen.emplace_back(name, info);
    div(h.context(), mk(row, 0),
        ComponentConfig{}
            .with_size(ComponentSize{expand(), percent(1.f)})
            .with_label(name + (info.expandable ? "/" : ""))
            .with_debug_name("custom_" + name));
  };

  const auto build = [&] {
    return tree_view(h.context(), mk(h.root(), 0), roots, cfg);
  };
  auto &state = build().ent().get<HasTreeViewState>();
  state.expanded_nodes.insert("src");
  state.selected_node_id = "util.h";
  h.layout_only();
  h.begin_frame();
  seen.clear();
  build();
  h.layout_only();

  CHECK(seen.size() == 4);
  if (seen.size() == 4) {
    CHECK(seen[0].first == "src" && seen[0].second.depth == 0 &&
          seen[0].second.expandable && seen[0].second.expanded);
    CHECK(seen[1].first == "main.cpp" && seen[1].second.depth == 1 &&
          !seen[1].second.expandable && !seen[1].second.selected);
    CHECK(seen[2].first == "util.h" && seen[2].second.selected);
    CHECK(seen[3].first == "README" && seen[3].second.depth == 0);
  }
  CHECK(h.find("tree_row_label") == nullptr);

  UIComponent *custom = h.find("custom_main.cpp");
  UIComponent *custom_root = h.find("custom_src");
  CHECK(custom != nullptr && custom_root != nullptr);
  if (custom && custom_root) {
    CHECK(UICollectionHolder::getEntityForID(custom->parent)
              ->get<UIComponentDebug>()
              .name() == "tree_row");
    CHECK_APPROX(custom->rect().x - custom_root->rect().x, cfg.indent_width);
  }
}

namespace {

using Action = ui_test::TestInputAction;
namespace inj = testing::input_injector;

constexpr uint8_t SHIFT = input::KeyChord::MOD_SHIFT;
#if defined(__APPLE__)
constexpr uint8_t PRIMARY = input::KeyChord::MOD_SUPER;
constexpr int PRIMARY_KEY = keys::LEFT_SUPER;
#else
constexpr uint8_t PRIMARY = input::KeyChord::MOD_CTRL;
constexpr int PRIMARY_KEY = keys::LEFT_CONTROL;
#endif

Entity &input_entity() {
  static Entity *entity = nullptr;
  if (!entity) {
    entity = &EntityHelper::createPermanentEntity();
    input::add_singleton_components(*entity, ui::default_keymap<Action>());
  }
  return *entity;
}

// One frame in the order an app runs it: injected keys through InputSystem
// and the default keymap, the context begins, the screen builds, layout
// runs, then tabbing, hit resolution and clicks finish the frame. Poking
// ctx.last_action by hand would skip the chord suppression that turns
// Shift+Left into TextSelectLeft, which is exactly where this could break.
// RevealKeyboardFocus is left out on purpose, so the scroll assertions
// prove the tree revealed its own cursor.
struct TreeFixture {
  ImmTestHarness h;
  std::vector<TreeNode<std::string>> roots;
  TreeViewConfig<std::string> cfg;
  ComponentConfig box;
  bool outside_button = false;
  bool last_changed = false;
  Entity *tree = nullptr;
  EntityID outside_id = -1;
  std::function<ElementResult()> custom_build;

  TreeFixture(bool multiple = false, bool drag = false)
      : roots{{"src",
               {{"main.cpp", {}, true},
                {"ui", {{"tree.h", {}, true}, {"menu.h", {}, true}}, false},
                {"util.h", {}, true}},
               false},
              {"README", {}, true},
              {"docs", {{"guide.md", {}, true}}, false}} {
    testing::test_input::detail::test_mode = true;
    testing::test_input::reset_all();
    inj::set_mouse_position(-50.f, -50.f);
    input_entity();
    cfg.get_id = [](const std::string &s) { return s; };
    cfg.get_label = [](const std::string &s) { return s; };
    if (multiple)
      cfg.selection_mode = TreeSelectionMode::Multiple;
    cfg.drag_and_drop = drag;
    box = ComponentConfig{}.with_size(
        ComponentSize{pixels(380.f), pixels(300.f)});
  }

  ~TreeFixture() { testing::test_input::reset_all(); }

  HasTreeViewState &state() { return tree->get<HasTreeViewState>(); }

  void frame() {
    inj::reset_frame();
    input::InputSystem input_system;
    Entity &in = input_entity();
    input_system.for_each_with(in, in.get<input::InputCollector>(),
                               in.get<input::ProvidesMaxGamepadID>(),
                               in.get<input::ProvidesInputMapping>(),
                               1.f / 60.f);
    h.begin_frame();
    BeginUIContextManager<Action> begin;
    begin.for_each_with(h.context_entity(), h.context(), 1.f / 60.f);

    ElementResult result =
        custom_build
            ? custom_build()
            : tree_view(h.context(), mk(h.root(), 0), roots, cfg, box);
    if (!custom_build && outside_button)
      outside_id =
          button(h.context(), mk(h.root(), 7),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(140.f), pixels(32.f)})
                     .with_absolute_position(500.f, 20.f)
                     .with_label("Outside")
                     .with_debug_name("outside"))
              .ent()
              .id;
    tree = &result.ent();
    last_changed = static_cast<bool>(result);
    h.layout_only();
    // layout_only marks every entity ever made as rendered. A real frame
    // clears that first and re-marks only what this build queued, and rows
    // a collapse just removed have to stop being tabbable.
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().was_rendered_to_screen = false;
    std::function<void(Entity &)> mark = [&](Entity &e) {
      if (!e.has<UIComponent>())
        return;
      e.get<UIComponent>().was_rendered_to_screen = true;
      for (EntityID child : e.get<UIComponent>().children) {
        auto opt = UICollectionHolder::getEntityForID(child);
        if (opt.valid())
          mark(opt.asE());
      }
    };
    for (const auto &cmd : h.context().render_cmds) {
      auto opt = UICollectionHolder::getEntityForID(cmd.id);
      if (opt.valid())
        mark(opt.asE());
    }

    MeasureScrollViews measure;
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<HasScrollView>() && e->has<UIComponent>())
        measure.for_each_with(*e, e->get<HasScrollView>(),
                              e->get<UIComponent>(), 0.f);
    HandleTabbing<Action> tabbing;
    // once() reads the context singleton, and a singleton outlives the
    // harness that registered it, so the fixture hands the system its own
    // context and does once()'s four lines here.
    tabbing.context = &h.context();
    h.context().focus_order = h.context().build_tab_order();
    for (EntityID id : h.context().focus_order)
      h.context().focused_ids.insert(id);
    if (!h.context().focus_order.empty())
      h.context().try_to_grab(h.context().focus_order.front());
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>())
        tabbing.for_each_with(*e, e->get<UIComponent>(), 0.f);
    ResolveHitTarget<Action> resolver;
    resolver.context = &h.context();
    resolver.resolve();
    HandleClicks<Action> clicks;
    clicks.context = &h.context();
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>() && e->has<HasClickListener>())
        clicks.for_each_with(*e, e->get<UIComponent>(),
                             e->get<HasClickListener>(), 0.f);
    ComputeVisualFocusId<Action> visual;
    visual.for_each_with(h.context_entity(), h.context(), 0.f);
    EndUIContextManager<Action> end;
    end.for_each_with(h.context_entity(), h.context(), 0.f);
  }

  void hold(uint8_t modifiers, bool down) {
    const std::pair<uint8_t, int> mod_keys[] = {
        {SHIFT, keys::LEFT_SHIFT}, {PRIMARY, PRIMARY_KEY}};
    for (auto [bit, key] : mod_keys) {
      if (!(modifiers & bit))
        continue;
      if (down)
        inj::set_key_held(key);
      else
        inj::set_key_up(key);
    }
  }

  void press(int key, uint8_t modifiers = 0) {
    // Spend the last press before adding this one. Injecting the same key
    // twice without a reset between them stacks its press count, and the
    // extra one then outlives the different key pressed after it.
    inj::reset_frame();
    hold(modifiers, true);
    inj::set_key_down(key);
    frame();
    inj::set_key_up(key);
    hold(modifiers, false);
  }

  Entity *row_entity(const std::string &id) {
    for (const auto &built : state().built_rows)
      if (built.id == id) {
        auto opt = UICollectionHolder::getEntityForID(built.entity);
        return opt.valid() ? &opt.asE() : nullptr;
      }
    return nullptr;
  }

  // Where the row is painted, scroll included, which is where a person
  // would click it.
  RectangleType row_rect(const std::string &id) {
    Entity *row = row_entity(id);
    return ui::detail::apply_ancestor_transform(
        *row, row->get<UIComponent>().rect());
  }

  void mouse_to(float x, float y) { inj::set_mouse_position(x, y); }
  void mouse_down(bool down) {
    inj::detail::mouse.active = true;
    inj::detail::mouse.left_down = down;
  }

  // A click is two frames: the press records it after layout, and the tree
  // reads it, modifiers still held, on the next build.
  void click_row(const std::string &id, uint8_t modifiers = 0) {
    const RectangleType rect = row_rect(id);
    mouse_to(rect.x + rect.width / 2.f, rect.y + rect.height / 2.f);
    hold(modifiers, true);
    mouse_down(true);
    frame();
    mouse_down(false);
    frame();
    hold(modifiers, false);
    mouse_to(-50.f, -50.f);
  }

  std::vector<std::string> visible_ids() {
    std::vector<std::string> ids;
    for (const auto &row : tree_visible_rows(roots, cfg, state()))
      ids.push_back(row.id);
    return ids;
  }
};

bool selection_is(HasTreeViewState &state,
                  std::initializer_list<const char *> ids) {
  if (state.selected_node_ids.size() != ids.size())
    return false;
  for (const char *id : ids)
    if (!state.is_selected(id))
      return false;
  return true;
}

} // namespace

TEST(tree_visible_rows_carry_parent_depth_and_sibling) {
  TreeFixture f;
  f.frame();
  f.state().expanded_nodes = {"src", "ui"};
  const auto rows = tree_visible_rows(f.roots, f.cfg, f.state());
  CHECK(rows.size() == 8);
  if (rows.size() == 8) {
    CHECK(rows[0].id == "src" && !rows[0].parent_id && rows[0].expanded);
    CHECK(rows[2].id == "ui" && rows[2].parent_id == "src" &&
          rows[2].depth == 1 && rows[2].sibling_index == 1);
    CHECK(rows[3].id == "tree.h" && rows[3].parent_id == "ui" &&
          rows[3].depth == 2 && !rows[3].expandable);
    // Collapsed docs keeps guide.md out, and docs is still the third root.
    CHECK(rows[7].id == "docs" && rows[7].sibling_index == 2 &&
          rows[7].expandable && !rows[7].expanded);
  }
}

TEST(tree_arrows_walk_visible_rows_and_clamp) {
  TreeFixture f;
  f.outside_button = true;
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  // The initial grab put focus on the first row, so the tree owns the keys.
  CHECK(f.h.context().focus_id == f.row_entity("src")->id);

  f.press(keys::DOWN);
  CHECK(f.state().cursor_node_id == "main.cpp");
  CHECK(f.state().selected_node_id == "main.cpp");
  CHECK(f.last_changed);
  CHECK(f.h.context().focus_id == f.row_entity("main.cpp")->id);
  CHECK(f.h.context().visual_focus_id == f.row_entity("main.cpp")->id);

  f.press(keys::DOWN);
  f.press(keys::DOWN); // ui is collapsed, so tree.h can't be a stop
  CHECK(f.state().cursor_node_id == "util.h");
  f.press(keys::UP);
  CHECK(f.state().cursor_node_id == "ui");

  f.press(keys::HOME);
  CHECK(f.state().cursor_node_id == "src");
  f.press(keys::UP);
  CHECK(f.state().cursor_node_id == "src");
  CHECK(!f.last_changed);

  f.press(keys::END);
  CHECK(f.state().cursor_node_id == "docs");
  f.press(keys::DOWN);
  // Clamped inside the tree. The tabbing arrows would have walked on to
  // the outside button, and a tree that leaks its last Down does both.
  CHECK(f.state().cursor_node_id == "docs");
  CHECK(f.h.context().focus_id == f.row_entity("docs")->id);
  CHECK(f.h.context().focus_id != f.outside_id);
}

TEST(tree_left_and_right_open_walk_in_and_come_back) {
  TreeFixture f;
  f.frame();

  f.press(keys::RIGHT);
  CHECK(f.state().is_expanded("src"));
  CHECK(f.state().cursor_node_id == "src");
  CHECK(f.visible_ids().size() == 6);
  f.press(keys::RIGHT);
  CHECK(f.state().cursor_node_id == "main.cpp");
  f.press(keys::RIGHT); // a leaf has nowhere to go
  CHECK(f.state().cursor_node_id == "main.cpp");
  CHECK(!f.last_changed);

  f.press(keys::LEFT); // closed row: go to the parent, don't collapse it
  CHECK(f.state().cursor_node_id == "src");
  CHECK(f.state().is_expanded("src"));
  f.press(keys::LEFT); // open row: collapse where it stands
  CHECK(!f.state().is_expanded("src"));
  CHECK(f.state().cursor_node_id == "src");
  f.press(keys::LEFT); // a closed root has no parent
  CHECK(f.state().cursor_node_id == "src");
  CHECK(!f.last_changed);

  // Focus is still on src's own row after the rows under it came and went.
  CHECK(f.h.context().focus_id == f.row_entity("src")->id);
}

TEST(tree_enter_and_space_toggle_like_the_old_click) {
  TreeFixture f;
  f.frame();
  f.press(keys::ENTER);
  CHECK(f.state().is_expanded("src"));
  CHECK(f.state().selected_node_id == "src");
  // Children on the same frame the key landed, not the next one.
  CHECK(f.row_entity("main.cpp") != nullptr);
  f.press(keys::SPACE);
  CHECK(!f.state().is_expanded("src"));
  f.press(keys::DOWN);
  f.press(keys::ENTER); // a leaf just selects
  CHECK(f.state().selected_node_id == "README");
  CHECK(f.last_changed);
}

TEST(tree_shift_extends_a_range_from_its_anchor) {
  TreeFixture f(true);
  f.frame();
  f.state().expanded_nodes = {"src", "ui"};
  f.frame();
  f.press(keys::DOWN); // main.cpp becomes the anchor
  f.press(keys::DOWN, SHIFT);
  f.press(keys::DOWN, SHIFT);
  CHECK(f.state().cursor_node_id == "tree.h");
  CHECK(selection_is(f.state(), {"main.cpp", "ui", "tree.h"}));
  CHECK(f.state().selection_anchor_id == "main.cpp");
  CHECK(f.state().selected_node_id == "tree.h");

  f.press(keys::UP, SHIFT); // the anchor held, so the range can shrink
  CHECK(selection_is(f.state(), {"main.cpp", "ui"}));
  f.press(keys::END, SHIFT);
  CHECK(f.state().selected_node_ids.size() == 7);
  CHECK(!f.state().is_selected("src"));

  f.press(keys::HOME); // a plain key collapses it and moves the anchor
  CHECK(selection_is(f.state(), {"src"}));
  CHECK(f.state().selection_anchor_id == "src");

  // Shift+click reads the same anchor, and doesn't open what it lands on.
  f.click_row("util.h", SHIFT);
  CHECK(f.state().cursor_node_id == "util.h");
  CHECK(f.state().selected_node_ids.size() == 6);
  CHECK(f.state().is_expanded("ui"));
}

TEST(tree_primary_modifier_toggles_rows_one_at_a_time) {
  TreeFixture f(true);
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  f.press(keys::DOWN);
  f.press(keys::DOWN, PRIMARY);
  f.press(keys::DOWN, PRIMARY);
  // The cursor walked to util.h and the selection didn't follow it.
  CHECK(f.state().cursor_node_id == "util.h");
  CHECK(selection_is(f.state(), {"main.cpp"}));
  CHECK(f.h.context().focus_id == f.row_entity("util.h")->id);

  f.press(keys::SPACE, PRIMARY);
  CHECK(selection_is(f.state(), {"main.cpp", "util.h"}));
  CHECK(f.state().selected_node_id == "util.h");
  f.press(keys::SPACE, PRIMARY);
  // Turning the primary off hands the job to a row that's still selected,
  // or is_selected would keep painting util.h.
  CHECK(selection_is(f.state(), {"main.cpp"}));
  CHECK(f.state().selected_node_id == "main.cpp");
  CHECK(!f.state().is_selected("util.h"));

  // Cmd/Ctrl+click on a closed folder selects it without opening it.
  f.click_row("docs", PRIMARY);
  CHECK(selection_is(f.state(), {"main.cpp", "docs"}));
  CHECK(!f.state().is_expanded("docs"));
  f.click_row("README"); // plain click starts over
  CHECK(selection_is(f.state(), {"README"}));
}

TEST(tree_single_select_is_what_it_was) {
  TreeFixture f;
  f.frame();
  f.click_row("src");
  CHECK(f.state().is_expanded("src"));
  CHECK(f.state().selected_node_id == "src");
  CHECK(f.row_entity("main.cpp") != nullptr);

  // Modifiers don't mean anything in Single mode: a Shift+click still
  // toggles and replaces, and the selection stays one id.
  f.click_row("docs", SHIFT);
  CHECK(f.state().is_expanded("docs"));
  CHECK(selection_is(f.state(), {"docs"}));
  f.click_row("guide.md", PRIMARY);
  CHECK(selection_is(f.state(), {"guide.md"}));

  f.frame();
  f.h.context().set_focus(f.row_entity("guide.md")->id);
  f.press(keys::UP, PRIMARY);
  CHECK(f.state().cursor_node_id == "docs");
  CHECK(selection_is(f.state(), {"docs"}));
  f.press(keys::DOWN, SHIFT);
  CHECK(selection_is(f.state(), {"guide.md"}));
}

TEST(tree_keys_belong_to_whatever_holds_focus) {
  TreeFixture f;
  f.outside_button = true;
  f.frame();
  f.state().select_only("README");
  f.frame();
  f.h.context().set_focus(f.outside_id);
  f.press(keys::DOWN);
  // The tree didn't move, and tabbing plainly spent the key instead.
  CHECK(f.state().selected_node_id == "README");
  CHECK(f.h.context().focus_id != f.outside_id);

  // Tab into the tree and the next arrow starts from the row Tab chose,
  // not from a cursor remembered before it.
  TreeFixture g;
  g.frame();
  g.state().expanded_nodes = {"src"};
  g.frame();
  g.press(keys::TAB);
  CHECK(g.h.context().focus_id == g.row_entity("main.cpp")->id);
  g.press(keys::DOWN);
  CHECK(g.state().cursor_node_id == "ui");

  // Opted out, the rows are plain buttons again: Down tabs, nothing selects.
  TreeFixture h;
  h.cfg.keyboard_navigation = false;
  h.frame();
  h.state().expanded_nodes = {"src"};
  h.frame();
  h.press(keys::DOWN);
  CHECK(h.h.context().focus_id == h.row_entity("main.cpp")->id);
  CHECK(h.state().selected_node_id.empty());
}

TEST(tree_cursor_scrolls_into_view) {
  TreeFixture f;
  f.roots.clear();
  for (int i = 0; i < 30; i++)
    f.roots.push_back({"row " + std::to_string(i), {}, true});
  f.box = ComponentConfig{}.with_size(
      ComponentSize{pixels(300.f), pixels(140.f)});
  f.frame();
  auto &scroll_entity =
      UICollectionHolder::getEntityForID(f.h.find("tree_scroll")->id).asE();
  auto &scroll = scroll_entity.get<HasScrollView>();
  CHECK(scroll.scroll_offset.y == 0.f);

  f.press(keys::END);
  CHECK(f.state().cursor_node_id == "row 29");
  CHECK(scroll.scroll_offset.y > 0.f);
  CHECK_APPROX(scroll.scroll_offset.y, scroll.scroll_target.y);
  const RectangleType view = scroll_entity.get<UIComponent>().rect();
  const RectangleType last = f.row_rect("row 29");
  CHECK(last.y >= view.y - 0.5f);
  CHECK(last.y + last.height <= view.y + view.height + 0.5f);

  f.press(keys::UP); // already showing: the view shouldn't jump
  const float settled = scroll.scroll_offset.y;
  f.press(keys::UP);
  CHECK_APPROX(scroll.scroll_offset.y, settled);

  f.press(keys::HOME);
  CHECK_APPROX(scroll.scroll_offset.y, 0.f);
  CHECK_APPROX(f.row_rect("row 0").y, view.y);
}

TEST(tree_custom_row_gets_the_cursor) {
  TreeFixture f(true);
  std::vector<TreeRowInfo> seen;
  std::vector<std::string> names;
  f.cfg.render_row = [&](Entity &row, const std::string &name,
                         const TreeRowInfo &info) {
    seen.push_back(info);
    names.push_back(name);
    div(f.h.context(), mk(row, 0),
        ComponentConfig{}
            .with_size(ComponentSize{expand(), percent(1.f)})
            .with_label(name)
            .with_skip_tabbing(true));
  };
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  f.press(keys::DOWN);
  seen.clear();
  names.clear();
  f.press(keys::DOWN, PRIMARY); // cursor leaves the selection behind
  CHECK(names.size() == seen.size());
  for (size_t i = 0; i < names.size(); i++) {
    CHECK(seen[i].visible_index == static_cast<int>(i));
    if (names[i] == "main.cpp")
      CHECK(seen[i].selected && !seen[i].cursor);
    if (names[i] == "ui")
      CHECK(!seen[i].selected && seen[i].cursor);
  }
}

TEST(tree_keyboard_walk_screenshot) {
  TreeFixture f(true);
  f.roots = {{"Manuscript",
              {{"Chapter 1 - Arrival",
                {{"Scene 1  The ferry", {}, true},
                 {"Scene 2  A locked room", {}, true},
                 {"Scene 3  Breakfast", {}, true}},
                false},
               {"Chapter 2 - The map",
                {{"Scene 4  Ink and salt", {}, true},
                 {"Scene 5  What the tide took", {}, true}},
                false},
               {"Chapter 3 - Ashes", {{"Scene 6  Embers", {}, true}}, false}},
              false},
             {"Appendix", {{"Family tree", {}, true}}, false},
             {"Notes", {}, true}};
  f.cfg.row_height = 37.f;
  f.cfg.indent_width = 26.f;

  const Color ink{232, 238, 248, 255};
  const Color muted{158, 172, 194, 255};
  f.custom_build = [&] {
    auto &ctx = f.h.context();
    auto screen = div(ctx, mk(f.h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
                          .with_custom_background(Color{10, 14, 22, 255})
                          .with_flex_direction(FlexDirection::Column)
                          .with_padding(Padding::all(pixels(30.f)))
                          .with_gap(pixels(16.f))
                          .with_debug_name("shot_root"));
    div(ctx, mk(screen.ent(), 90),
        ComponentConfig{}
            .with_label("Document outline")
            .with_size(ComponentSize{expand(), pixels(34.f)})
            .with_custom_text_color(ink)
            .with_font_size(26.f)
            .with_debug_name("shot_title"));
    auto body = div(ctx, mk(screen.ent(), 91),
                    ComponentConfig{}
                        .with_size(ComponentSize{expand(), pixels(446.f)})
                        .with_flex_direction(FlexDirection::Row)
                        .with_gap(pixels(20.f))
                        .with_transparent_bg());
    auto panel = div(ctx, mk(body.ent(), 0),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(438.f), pixels(446.f)})
                         .with_custom_background(Color{20, 28, 42, 255})
                         .with_border(Color{58, 74, 102, 255}, pixels(1.f))
                         .with_padding(Padding::all(pixels(10.f)))
                         .with_flex_direction(FlexDirection::Column));
    auto result = tree_view(ctx, mk(panel.ent(), 0), f.roots, f.cfg,
                            ComponentConfig{}
                                .with_size(ComponentSize{expand(), expand()})
                                .with_custom_text_color(ink)
                                .with_font_size(19.f));
    auto side = div(ctx, mk(body.ent(), 1),
                    ComponentConfig{}
                        .with_size(ComponentSize{expand(), pixels(446.f)})
                        .with_flex_direction(FlexDirection::Column)
                        .with_gap(pixels(8.f))
                        .with_padding(Padding::all(pixels(6.f)))
                        .with_transparent_bg());
    const auto line = [&](int index, const std::string &text, Color color,
                          float size = 17.f, float height = 24.f) {
      div(ctx, mk(side.ent(), index),
          ComponentConfig{}
              .with_label(text)
              .with_size(ComponentSize{expand(), pixels(height)})
              .with_alignment(TextAlignment::Left)
              .with_custom_text_color(color)
              .with_font_size(size)
              .with_skip_tabbing(true));
    };
    line(0, "Selected", ink, 20.f, 28.f);
    int index = 1;
    auto &state = result.ent().get<HasTreeViewState>();
    for (const auto &row : tree_visible_rows(f.roots, f.cfg, state))
      if (state.is_selected(row.id))
        line(index++, "-  " + row.id, Color{150, 194, 255, 255}, 16.f);
    line(20, "", muted, 16.f, 14.f);
    line(21, "How it got there", ink, 20.f, 28.f);
    line(22, "Right, Right opens a chapter", muted, 16.f);
    line(23, "Shift+Down x3 takes the range", muted, 16.f);
    line(24, "Cmd/Ctrl+Down walks off it", muted, 16.f);
    line(25, "Cmd/Ctrl+Space adds one more", muted, 16.f);
    div(ctx, mk(screen.ent(), 92),
        ComponentConfig{}
            .with_label("Arrows walk visible rows only. Left goes to the parent, Home and End take the ends.")
            .with_size(ComponentSize{expand(), pixels(44.f)})
            .with_custom_text_color(muted)
            .with_font_size(16.f)
            .with_skip_tabbing(true));
    return result;
  };

  f.frame();
  f.state().expanded_nodes = {"Manuscript", "Chapter 2 - The map"};
  f.frame();
  f.press(keys::DOWN);  // Chapter 1
  f.press(keys::RIGHT); // open it where it stands
  f.press(keys::RIGHT); // Scene 1, and the anchor
  f.press(keys::DOWN, SHIFT);
  f.press(keys::DOWN, SHIFT);
  f.press(keys::DOWN, SHIFT); // through Chapter 2's heading
  f.press(keys::DOWN, PRIMARY);
  f.press(keys::DOWN, PRIMARY);
  f.press(keys::SPACE, PRIMARY); // plus Scene 5, away from the range
  CHECK(f.state().cursor_node_id == "Scene 5  What the tide took");
  CHECK(f.state().selected_node_ids.size() == 5);
  CHECK(f.state().selection_anchor_id == "Scene 5  What the tide took");
  f.mouse_to(-50.f, -50.f);
  f.frame();

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{10, 14, 22, 255});
  RenderImm<Action>{}.for_each_with_derived(f.h.root(), f.h.context(), fonts,
                                            0.f);
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  const std::filesystem::path out = "/tmp/wordproc-wp-p04b-tree-keyboard.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}

namespace {

bool painted(TreeFixture &f, const char *name) {
  UIComponent *cmp = f.h.find(name);
  return cmp && cmp->was_rendered_to_screen;
}

RectangleType scroll_rect(TreeFixture &f) {
  Entity &scroll =
      UICollectionHolder::getEntityForID(f.h.find("tree_scroll")->id).asE();
  return ui::detail::apply_ancestor_transform(scroll,
                                              scroll.get<UIComponent>().rect());
}

// Press on the row, let hit resolution name it, then move. The threshold is
// the mouse's own press_moved, so a drag that never moved stays a click.
void start_drag(TreeFixture &f, const std::string &id) {
  const RectangleType rect = f.row_rect(id);
  f.mouse_to(rect.x + rect.width / 2.f, rect.y + rect.height / 2.f);
  f.mouse_down(true);
  f.frame();
}

void drag_to(TreeFixture &f, float x, float y) {
  f.mouse_to(x, y);
  f.frame();
}

// Just inside the top of a row, at the indent for a depth: the line between
// that row and the one above it, saying which parent it means.
void drag_to_boundary(TreeFixture &f, const std::string &below, int depth) {
  const RectangleType view = scroll_rect(f);
  const RectangleType rect = f.row_rect(below);
  drag_to(f, view.x + static_cast<float>(depth) * f.cfg.indent_width + 4.f,
          rect.y + 2.f);
}

void drag_into(TreeFixture &f, const std::string &id) {
  const RectangleType rect = f.row_rect(id);
  drag_to(f, rect.x + rect.width / 2.f, rect.y + rect.height / 2.f);
}

void release_drag(TreeFixture &f) {
  f.mouse_down(false);
  f.frame(); // the drop lands here
  f.frame(); // and its release must not come back as a click
  f.mouse_to(-50.f, -50.f);
}

// The caller's half, written the obvious way. If target_index didn't count
// the list without the dragged node, a downward reorder would land one
// place short and this would catch it.
bool apply_drop(std::vector<TreeNode<std::string>> &roots,
                const TreeDropEvent &event) {
  std::function<std::vector<TreeNode<std::string>> *(
      std::vector<TreeNode<std::string>> &, const std::string &)>
      children_of = [&](std::vector<TreeNode<std::string>> &nodes,
                        const std::string &id)
      -> std::vector<TreeNode<std::string>> * {
    for (auto &node : nodes) {
      if (node.data == id)
        return &node.children;
      if (auto *found = children_of(node.children, id))
        return found;
    }
    return nullptr;
  };
  std::function<bool(std::vector<TreeNode<std::string>> &,
                     TreeNode<std::string> &)>
      take = [&](std::vector<TreeNode<std::string>> &nodes,
                 TreeNode<std::string> &out) {
        for (size_t i = 0; i < nodes.size(); i++) {
          if (nodes[i].data == event.dragged_id) {
            out = std::move(nodes[i]);
            nodes.erase(nodes.begin() + static_cast<long>(i));
            return true;
          }
          if (take(nodes[i].children, out))
            return true;
        }
        return false;
      };
  TreeNode<std::string> moved;
  if (!take(roots, moved))
    return false;
  auto *target =
      event.target_parent_id ? children_of(roots, *event.target_parent_id)
                             : &roots;
  if (!target)
    return false;
  const int at =
      std::clamp(event.target_index, 0, static_cast<int>(target->size()));
  target->insert(target->begin() + at, std::move(moved));
  return true;
}

} // namespace

TEST(tree_drag_reorders_among_siblings) {
  TreeFixture f = TreeFixture(false, true);
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();

  start_drag(f, "main.cpp");
  drag_to_boundary(f, "README", 1);
  CHECK(f.state().drag.has_value());
  CHECK(painted(f, "tree_drop_line"));
  CHECK(painted(f, "tree_drag_ghost"));
  if (f.state().drag && f.state().drag->target) {
    const auto &target = *f.state().drag->target;
    CHECK(target.parent_id == "src");
    CHECK(target.index == 2); // after removal: ui, util.h, then main.cpp
    CHECK(target.kind == TreeDropKind::Reorder);
    CHECK(!target.into_id);
    // The line sits at the boundary it means, indented to its depth.
    UIComponent *line = f.h.find("tree_drop_line");
    Entity &line_entity = UICollectionHolder::getEntityForID(line->id).asE();
    const RectangleType drawn = ui::detail::apply_ancestor_transform(
        line_entity, line->rect());
    CHECK_APPROX(drawn.y + drawn.height / 2.f, f.row_rect("README").y);
    CHECK_APPROX(drawn.x, scroll_rect(f).x + f.cfg.indent_width);
  } else {
    CHECK(false);
  }

  release_drag(f);
  CHECK(!f.state().drag);
  CHECK(f.state().drop_events.size() == 1);
  if (f.state().drop_events.size() == 1) {
    const auto event = f.state().take_drop_events().front();
    CHECK(event.dragged_id == "main.cpp");
    CHECK(event.source_parent_id == "src" && event.source_index == 0);
    CHECK(event.target_parent_id == "src" && event.target_index == 2);
    CHECK(apply_drop(f.roots, event));
    f.frame();
    CHECK(f.visible_ids() ==
          std::vector<std::string>(
              {"src", "ui", "util.h", "main.cpp", "README", "docs"}));
  }
  // The release didn't also click main.cpp, and it stays selected.
  CHECK(f.state().selected_node_id == "main.cpp");
  CHECK(f.state().is_expanded("src"));
}

TEST(tree_focus_follows_the_dropped_node_not_its_old_entity) {
  TreeFixture f = TreeFixture(false, true);
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  start_drag(f, "main.cpp");
  drag_to_boundary(f, "README", 1);
  release_drag(f);
  CHECK(f.state().drop_events.size() == 1);
  if (f.state().drop_events.empty())
    return;
  // The caller applies the queued drop after the build, the way the WM
  // outline does. Rows are keyed by visible index, so the entity holding
  // focus shows ui on the next build and main.cpp has moved down two rows.
  CHECK(apply_drop(f.roots, f.state().take_drop_events().front()));
  f.frame();
  f.frame();
  CHECK(f.state().cursor_node_id == "main.cpp");
  Entity *dropped = f.row_entity("main.cpp");
  CHECK(dropped && f.h.context().focus_id == dropped->id);
}

TEST(tree_drag_reparents_on_a_line_and_into_a_row) {
  TreeFixture f = TreeFixture(false, true);
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  start_drag(f, "util.h");
  drag_to_boundary(f, "docs", 0);
  CHECK(f.state().drag && f.state().drag->target);
  if (f.state().drag && f.state().drag->target) {
    CHECK(!f.state().drag->target->parent_id);
    CHECK(f.state().drag->target->index == 2);
    CHECK(f.state().drag->target->kind == TreeDropKind::Reparent);
  }
  release_drag(f);
  CHECK(f.state().drop_events.size() == 1);
  if (!f.state().drop_events.empty()) {
    CHECK(apply_drop(f.roots, f.state().take_drop_events().front()));
    f.frame();
    CHECK(f.visible_ids() ==
          std::vector<std::string>(
              {"src", "main.cpp", "ui", "README", "util.h", "docs"}));
  }

  // The middle of a folder means inside it, with the row highlighted and
  // no line anywhere to promise a sibling.
  TreeFixture g = TreeFixture(false, true);
  g.frame();
  g.state().expanded_nodes = {"src"};
  g.frame();
  start_drag(g, "README");
  drag_into(g, "docs");
  CHECK(g.state().drag && g.state().drag->target);
  if (g.state().drag && g.state().drag->target) {
    CHECK(g.state().drag->target->into_id == "docs");
    CHECK(g.state().drag->target->parent_id == "docs");
    CHECK(g.state().drag->target->index == 1); // after guide.md
    CHECK(g.state().drag->target->kind == TreeDropKind::Reparent);
  }
  CHECK(!painted(g, "tree_drop_line"));
  CHECK(g.row_entity("docs")->has<HasBorder>());
  release_drag(g);
  CHECK(g.state().drop_events.size() == 1);
  if (!g.state().drop_events.empty()) {
    const auto event = g.state().take_drop_events().front();
    CHECK(event.into_id == "docs");
    CHECK(apply_drop(g.roots, event));
    g.state().expanded_nodes.insert("docs");
    g.frame();
    CHECK(g.visible_ids().back() == "README");
  }
}

TEST(tree_drag_indent_picks_the_depth_at_a_boundary) {
  TreeFixture f = TreeFixture(false, true);
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  start_drag(f, "docs");

  // The same boundary, above README, is two places. Shallow is the next
  // root, deep is src's last child, and the line moves to say which.
  drag_to_boundary(f, "README", 0);
  CHECK(f.state().drag && f.state().drag->target);
  if (f.state().drag && f.state().drag->target) {
    CHECK(!f.state().drag->target->parent_id);
    CHECK(f.state().drag->target->depth == 0);
  }
  UIComponent *line = f.h.find("tree_drop_line");
  const float shallow_x = line->rect().x;
  drag_to_boundary(f, "README", 1);
  CHECK(f.state().drag && f.state().drag->target);
  if (f.state().drag && f.state().drag->target) {
    CHECK(f.state().drag->target->parent_id == "src");
    CHECK(f.state().drag->target->depth == 1);
    CHECK(f.state().drag->target->index == 3);
  }
  CHECK(f.h.find("tree_drop_line")->rect().x > shallow_x);
  release_drag(f);
  CHECK(f.state().drop_events.size() == 1);
}

TEST(tree_drag_refuses_itself_and_its_own_descendants) {
  TreeFixture f = TreeFixture(false, true);
  f.frame();
  f.state().expanded_nodes = {"src", "ui"};
  f.frame();
  start_drag(f, "src");

  drag_into(f, "ui"); // a descendant can't become the parent
  CHECK(f.state().drag && !f.state().drag->target);
  CHECK(!painted(f, "tree_drop_line"));
  CHECK(painted(f, "tree_drag_ghost"));
  drag_to_boundary(f, "tree.h", 2); // nor can a line inside the subtree
  CHECK(f.state().drag && !f.state().drag->target);
  drag_into(f, "src"); // nor the node itself
  CHECK(f.state().drag && !f.state().drag->target);

  // The boundary below the whole subtree at root depth is still honest.
  drag_to_boundary(f, "docs", 0);
  CHECK(f.state().drag && f.state().drag->target);
  drag_into(f, "ui");
  release_drag(f);
  CHECK(f.state().drop_events.empty());
  CHECK(f.state().is_expanded("src")); // and the release wasn't a click
}

TEST(tree_drag_escape_cancels_and_holding_does_not_restart) {
  TreeFixture f = TreeFixture(false, true);
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  start_drag(f, "main.cpp");
  drag_to_boundary(f, "README", 1);
  CHECK(f.state().drag.has_value());

  f.press(keys::ESCAPE);
  CHECK(!f.state().drag);
  CHECK(!painted(f, "tree_drop_line"));
  // Still holding the button down and moving: Escape meant it.
  drag_to_boundary(f, "docs", 0);
  CHECK(!f.state().drag);
  release_drag(f);
  CHECK(f.state().drop_events.empty());
  CHECK(f.state().is_expanded("src"));

  // A fresh press drags again, so the cancel didn't latch.
  start_drag(f, "main.cpp");
  drag_to_boundary(f, "README", 1);
  CHECK(f.state().drag.has_value());
  release_drag(f);
  CHECK(f.state().drop_events.size() == 1);
}

TEST(tree_drag_leaves_clicks_and_the_default_alone) {
  TreeFixture f = TreeFixture(false, true);
  f.frame();
  // Under the threshold it's an ordinary click, expansion included. It
  // lands a frame later than it used to, because the click now fires on
  // the release and the tree reads it on the next build.
  f.click_row("src");
  f.frame();
  CHECK(f.state().is_expanded("src"));
  CHECK(f.state().selected_node_id == "src");
  CHECK(f.state().drop_events.empty());

  // Dragging a folder and letting go where it started must not collapse it.
  start_drag(f, "src");
  drag_to_boundary(f, "docs", 0);
  drag_into(f, "src");
  release_drag(f);
  CHECK(f.state().drop_events.empty());
  CHECK(f.state().is_expanded("src"));

  // Off by default: the same gestures select on the press and queue nothing.
  TreeFixture g;
  g.frame();
  g.state().expanded_nodes = {"src"};
  g.frame();
  start_drag(g, "main.cpp");
  drag_to_boundary(g, "README", 1);
  CHECK(!g.state().drag);
  CHECK(!painted(g, "tree_drag_ghost"));
  release_drag(g);
  CHECK(g.state().drop_events.empty());
}

TEST(tree_drag_refusals_no_ops_and_outside) {
  TreeFixture f = TreeFixture(false, true);
  f.cfg.can_drop = [](const std::string &,
                      const std::optional<std::string> &parent) {
    return parent.has_value(); // nothing may become a root
  };
  f.frame();
  f.state().expanded_nodes = {"src"};
  f.frame();
  start_drag(f, "util.h");
  drag_to_boundary(f, "docs", 0);
  CHECK(f.state().drag && !f.state().drag->target);
  CHECK(!painted(f, "tree_drop_line"));

  drag_to(f, scroll_rect(f).x + 20.f, scroll_rect(f).y - 30.f);
  CHECK(f.state().drag && !f.state().drag->target);
  // Where it already sits, on both sides of itself.
  drag_to_boundary(f, "util.h", 1);
  CHECK(f.state().drag && !f.state().drag->target);
  drag_to_boundary(f, "README", 1);
  CHECK(f.state().drag && !f.state().drag->target);
  release_drag(f);
  CHECK(f.state().drop_events.empty());
}

TEST(tree_drag_edge_scrolls_and_keeps_the_selection_honest) {
  TreeFixture f = TreeFixture(false, true);
  f.roots.clear();
  for (int i = 0; i < 30; i++)
    f.roots.push_back({"row " + std::to_string(i), {}, true});
  f.box = ComponentConfig{}.with_size(
      ComponentSize{pixels(300.f), pixels(140.f)});
  f.frame();
  auto &scroll = UICollectionHolder::getEntityForID(f.h.find("tree_scroll")->id)
                     .asE()
                     .get<HasScrollView>();
  start_drag(f, "row 0");
  const RectangleType view = scroll_rect(f);
  for (int i = 0; i < 12; i++)
    drag_to(f, view.x + 30.f, view.y + view.height - 2.f);
  CHECK(scroll.scroll_offset.y > 10.f);
  CHECK(f.state().drag.has_value());
  release_drag(f);

  // Dragging a selected row keeps a multiple selection; dragging one
  // outside it starts from that row, the way a plain click would.
  TreeFixture g = TreeFixture(true, true);
  g.frame();
  g.state().expanded_nodes = {"src"};
  g.frame();
  g.state().selected_node_ids = {"main.cpp", "util.h"};
  g.state().selected_node_id = "util.h";
  start_drag(g, "main.cpp");
  drag_to_boundary(g, "README", 1);
  CHECK(g.state().selected_node_ids.size() == 2);
  g.press(keys::ESCAPE);
  release_drag(g);
  start_drag(g, "docs");
  drag_to_boundary(g, "README", 0);
  CHECK(selection_is(g.state(), {"docs"}));
  release_drag(g);
}

TEST(tree_custom_row_knows_it_is_dragging) {
  TreeFixture f = TreeFixture(false, true);
  std::vector<std::pair<std::string, TreeRowInfo>> seen;
  f.cfg.render_row = [&](Entity &row, const std::string &name,
                         const TreeRowInfo &info) {
    seen.emplace_back(name, info);
    div(f.h.context(), mk(row, 0),
        ComponentConfig{}
            .with_size(ComponentSize{expand(), percent(1.f)})
            .with_label(name)
            .with_skip_tabbing(true));
  };
  f.frame();
  start_drag(f, "README");
  seen.clear();
  drag_into(f, "docs");
  for (const auto &[name, info] : seen) {
    if (name == "README")
      CHECK(info.dragging && !info.drop_target);
    if (name == "docs")
      CHECK(info.drop_target && !info.dragging);
  }
  release_drag(f);
}

TEST(tree_drag_mid_flight_screenshot) {
  TreeFixture f = TreeFixture(true, true);
  f.roots = {{"Manuscript",
              {{"Chapter 1 - Arrival",
                {{"Scene 1  The ferry", {}, true},
                 {"Scene 2  A locked room", {}, true},
                 {"Scene 3  Breakfast", {}, true}},
                false},
               {"Chapter 2 - The map",
                {{"Scene 4  Ink and salt", {}, true},
                 {"Scene 5  What the tide took", {}, true}},
                false},
               {"Chapter 3 - Ashes", {{"Scene 6  Embers", {}, true}}, false}},
              false},
             {"Appendix", {{"Family tree", {}, true}}, false},
             {"Notes", {}, true}};
  f.cfg.row_height = 37.f;
  f.cfg.indent_width = 26.f;

  const Color ink{232, 238, 248, 255};
  const Color muted{158, 172, 194, 255};
  f.custom_build = [&] {
    auto &ctx = f.h.context();
    auto screen = div(ctx, mk(f.h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
                          .with_custom_background(Color{10, 14, 22, 255})
                          .with_flex_direction(FlexDirection::Column)
                          .with_padding(Padding::all(pixels(30.f)))
                          .with_gap(pixels(16.f))
                          .with_debug_name("shot_root"));
    div(ctx, mk(screen.ent(), 90),
        ComponentConfig{}
            .with_label("Document outline")
            .with_size(ComponentSize{expand(), pixels(34.f)})
            .with_custom_text_color(ink)
            .with_font_size(26.f)
            .with_debug_name("shot_title"));
    auto body = div(ctx, mk(screen.ent(), 91),
                    ComponentConfig{}
                        .with_size(ComponentSize{expand(), pixels(446.f)})
                        .with_flex_direction(FlexDirection::Row)
                        .with_gap(pixels(20.f))
                        .with_transparent_bg());
    auto panel = div(ctx, mk(body.ent(), 0),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(438.f), pixels(446.f)})
                         .with_custom_background(Color{20, 28, 42, 255})
                         .with_border(Color{58, 74, 102, 255}, pixels(1.f))
                         .with_padding(Padding::all(pixels(10.f)))
                         .with_flex_direction(FlexDirection::Column));
    auto result = tree_view(ctx, mk(panel.ent(), 0), f.roots, f.cfg,
                            ComponentConfig{}
                                .with_size(ComponentSize{expand(), expand()})
                                .with_custom_text_color(ink)
                                .with_font_size(19.f));
    auto side = div(ctx, mk(body.ent(), 1),
                    ComponentConfig{}
                        .with_size(ComponentSize{expand(), pixels(446.f)})
                        .with_flex_direction(FlexDirection::Column)
                        .with_gap(pixels(8.f))
                        .with_padding(Padding::all(pixels(6.f)))
                        .with_transparent_bg());
    const auto line = [&](int index, const std::string &text, Color color,
                          float size = 16.f, float height = 24.f) {
      div(ctx, mk(side.ent(), index),
          ComponentConfig{}
              .with_label(text)
              .with_size(ComponentSize{expand(), pixels(height)})
              .with_alignment(TextAlignment::Left)
              .with_custom_text_color(color)
              .with_font_size(size)
              .with_skip_tabbing(true));
    };
    auto &state = result.ent().get<HasTreeViewState>();
    line(0, "Drop preview", ink, 20.f, 28.f);
    if (state.drag && state.drag->target) {
      const auto &target = *state.drag->target;
      line(1, "Moving  " + state.drag->id, Color{150, 194, 255, 255});
      line(2, std::string("Kind  ") +
                  (target.kind == TreeDropKind::Reparent ? "reparent"
                                                         : "reorder"),
           muted);
      line(3, "Into  " + target.parent_id.value_or("(roots)"), muted);
      line(4, "At index  " + std::to_string(target.index), muted);
    }
    line(10, "", muted, 16.f, 14.f);
    line(11, "The line is the promise", ink, 20.f, 28.f);
    line(12, "Its indent says which parent,", muted);
    line(13, "and the middle of a chapter", muted);
    line(14, "highlights instead, because", muted);
    line(15, "that drop goes inside it.", muted);
    line(16, "", muted, 16.f, 10.f);
    line(17, "A scene can't land in itself,", muted);
    line(18, "Escape cancels, and the app", muted);
    line(19, "gets one event to apply.", muted);
    div(ctx, mk(screen.ent(), 92),
        ComponentConfig{}
            .with_label("Scene 3 is still sitting, dimmed, where it was. "
                        "Nothing moves until the app applies the drop.")
            .with_size(ComponentSize{expand(), pixels(44.f)})
            .with_custom_text_color(muted)
            .with_font_size(16.f)
            .with_skip_tabbing(true));
    return result;
  };

  f.frame();
  f.state().expanded_nodes = {"Manuscript", "Chapter 1 - Arrival",
                             "Chapter 2 - The map"};
  f.frame();
  start_drag(f, "Scene 3  Breakfast");
  drag_to_boundary(f, "Scene 5  What the tide took", 2);
  CHECK(f.state().drag && f.state().drag->target);
  if (f.state().drag && f.state().drag->target) {
    CHECK(f.state().drag->target->parent_id == "Chapter 2 - The map");
    CHECK(f.state().drag->target->index == 1);
    CHECK(f.state().drag->target->kind == TreeDropKind::Reparent);
  }
  CHECK(painted(f, "tree_drop_line"));
  CHECK(painted(f, "tree_drag_ghost"));

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  // The line and ghost are plain divs, but "both renderers get them free"
  // is a claim worth sampling rather than asserting from the shape of the
  // code. The screenshot below is the immediate one.
  for (bool batched : {true, false}) {
    graphics::begin_frame();
    graphics::clear_background(Color{10, 14, 22, 255});
    if (batched)
      RenderBatched<Action>{}.for_each_with_derived(f.h.root(), f.h.context(),
                                                    fonts, 0.f);
    else
      RenderImm<Action>{}.for_each_with_derived(f.h.root(), f.h.context(),
                                                fonts, 0.f);
    graphics::end_frame();
    auto capture = capture_render_texture_rgba(graphics::get_render_texture());
    CHECK(capture.has_value());
    if (capture) {
      UIComponent *line_cmp = f.h.find("tree_drop_line");
      Entity &line_entity =
          UICollectionHolder::getEntityForID(line_cmp->id).asE();
      const RectangleType drawn = ui::detail::apply_ancestor_transform(
          line_entity, line_cmp->rect());
      const int x = static_cast<int>(drawn.x + drawn.width - 6.f);
      const int y = static_cast<int>(drawn.y + drawn.height / 2.f);
      const size_t at =
          (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) *
          4;
      // The theme accent, well away from the panel behind it.
      CHECK(capture->pixels[at + 2] > 180 && capture->pixels[at] > 80);
    }
    if (batched)
      f.frame(); // a renderer consumes the frame's commands
  }
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (png) {
    const std::filesystem::path out = "/tmp/wordproc-wp-p04c-tree-drag.png";
    std::ofstream file(out, std::ios::binary);
    file.write(reinterpret_cast<const char *>(png->bytes.data()),
               static_cast<std::streamsize>(png->bytes.size()));
    file.close();
    CHECK(std::filesystem::file_size(out) > 1000);
  }
  release_drag(f);
  CHECK(f.state().drop_events.size() == 1);
}


// A row is the same entity wherever the tree puts it, and the chevron turns
// instead of swapping glyphs.
TEST(tree_rows_keep_identity_and_the_chevron_turns) {
  ImmTestHarness h;
  h.context().dt = 0.03f;
  std::vector<TreeNode<std::string>> roots = {
      {"src", {{"main.cpp", {}, true}, {"util.h", {}, true}}, false},
      {"docs", {{"guide.md", {}, true}}, false},
      {"README", {}, true}};
  TreeViewConfig<std::string> cfg;
  cfg.get_id = [](const std::string &s) { return s; };
  cfg.get_label = [](const std::string &s) { return s; };
  cfg.animate_chevron = true;
  std::map<std::string, EntityID> row_for;
  std::map<std::string, float> angle_for;
  cfg.render_row = [&](Entity &row, const std::string &name,
                       const TreeRowInfo &info) {
    row_for[name] = row.id;
    angle_for[name] = info.chevron_degrees;
    div(h.context(), mk(row, 0),
        ComponentConfig{}
            .with_size(ComponentSize{expand(), percent(1.f)})
            .with_label(name));
  };
  auto frame = [&] { return tree_view(h.context(), mk(h.root(), 0), roots, cfg); };
  auto &state = frame().ent().get<HasTreeViewState>();
  h.layout_only();
  const EntityID docs = row_for["docs"], readme = row_for["README"];
  CHECK_APPROX(angle_for["src"], 0.f);

  state.expanded_nodes.insert("src");
  h.begin_frame();
  frame();
  h.layout_only();
  // Two rows appeared above them; they are still themselves.
  CHECK(row_for["docs"] == docs);
  CHECK(row_for["README"] == readme);
  CHECK(row_for.count("main.cpp") && row_for["main.cpp"] != docs);
  CHECK(angle_for["src"] > 5.f && angle_for["src"] < 85.f);
  for (int i = 0; i < 10; i++) {
    h.begin_frame();
    frame();
    h.layout_only();
  }
  CHECK_APPROX(angle_for["src"], 90.f);

  // Inserting a root above everything does not renumber the tree either.
  roots.insert(roots.begin(), {"assets", {}, true});
  h.begin_frame();
  frame();
  h.layout_only();
  CHECK(row_for["docs"] == docs && row_for["README"] == readme);
}

TEST(tree_chevron_is_a_glyph_until_asked_and_lands_when_reduced) {
  ImmTestHarness h;
  const std::vector<TreeNode<std::string>> roots = {
      {"src", {{"main.cpp", {}, true}}, false}};
  TreeViewConfig<std::string> cfg;
  cfg.get_id = [](const std::string &s) { return s; };
  cfg.get_label = [](const std::string &s) { return s; };
  auto frame = [&] { return tree_view(h.context(), mk(h.root(), 0), roots, cfg); };
  frame();
  h.layout_only();
  CHECK(h.find("tree_chevron") == nullptr);
  auto *label = h.find("tree_row_label");
  CHECK(label != nullptr);
  if (label)
    CHECK(UICollectionHolder::getEntityForID(label->id)
              ->get<HasLabel>()
              .label.rfind("> ", 0) == 0);

  cfg.animate_chevron = true;
  motion::set_reduced(true);
  h.begin_frame();
  auto &state = frame().ent().get<HasTreeViewState>();
  h.layout_only();
  state.expanded_nodes.insert("src");
  h.context().dt = 0.016f;
  h.begin_frame();
  frame();
  h.layout_only();
  motion::set_reduced(false);
  CHECK(h.find("tree_chevron") != nullptr);
  auto *row = h.find("tree_row");
  CHECK(row != nullptr);
  if (row) {
    auto ent = UICollectionHolder::getEntityForID(row->id);
    CHECK(ent->has<HasTreeChevronState>());
    if (ent->has<HasTreeChevronState>())
      CHECK_APPROX(ent->get<HasTreeChevronState>().angle.value(), 90.f);
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("tree_view tests");
  graphics::shutdown();
  return result;
}

