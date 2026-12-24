#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/systems.h>
#include <afterhours/src/plugins/ui/tree_view.h>

#include <filesystem>
#include <map>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

VirtualTreeRow dir(std::string id, std::string label, int depth) {
  return {std::move(id), std::move(label), depth, true, true};
}

VirtualTreeRow file(std::string id, std::string label, int depth) {
  return {std::move(id), std::move(label), depth, false, true};
}

struct Fixture {
  ImmTestHarness h;
  std::vector<VirtualTreeRow> rows;
  VirtualTreeState state;
  std::vector<size_t> built;
  std::map<size_t, TreeRowInfo> infos;
  std::map<size_t, EntityID> entities;
  Entity *tree = nullptr;
  float height = 280.f;

  VirtualTreeResult build() {
    h.begin_frame();
    built.clear();
    infos.clear();
    entities.clear();
    VirtualTreeConfig tc;
    tc.render_row = [this](Entity &row, size_t index, const VirtualTreeRow &,
                           const TreeRowInfo &info) {
      built.push_back(index);
      infos[index] = info;
      entities[index] = row.id;
    };
    auto result = virtual_tree(
        h.context(), mk(h.root(), 0), rows, state, tc,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(360), pixels(height)})
            .with_absolute_position(0, 0)
            .with_skip_grid_snap(true)
            .with_debug_name("tree"));
    tree = &result.ent();
    h.layout_only();
    return result;
  }

  VirtualTreeResult key(ui_test::TestInputAction action) {
    h.context().set_focus(tree->id);
    h.context().last_action = action;
    return build();
  }

  bool built_id(std::string_view id) const {
    return std::any_of(built.begin(), built.end(),
                       [&](size_t i) { return rows[i].id == id; });
  }

  float scroll() const { return tree->get<HasScrollView>().scroll_offset.y; }
};

void run_clicks(ImmTestHarness &h) {
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> sys;
  sys.context = &h.context();
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      sys.for_each_with(*e, e->get<UIComponent>(), e->get<HasClickListener>(),
                        0.f);
}

void click(ImmTestHarness &h, EntityID id) {
  Entity &e = UICollectionHolder::getEntityForID(id).asE();
  const auto rect = e.get<UIComponent>().rect();
  h.context().mouse.pos = input::MousePosition{
      rect.x + 40.f, rect.y + rect.height / 2.f};
  h.context().mouse.left_down = true;
  h.context().mouse.just_pressed = true;
  h.context().mouse.press_moved = false;
  h.context().set_hot(h.context().ROOT);
  h.context().set_active(h.context().ROOT);
  run_clicks(h);
  h.context().mouse.left_down = false;
  h.context().mouse.just_pressed = false;
}

std::vector<VirtualTreeRow> big_tree() {
  std::vector<VirtualTreeRow> rows;
  rows.push_back({"section:changes", "Changes", 0, false, false});
  for (int d = 0; d < 100; d++) {
    rows.push_back(dir(fmt::format("module-{:03}/", d),
                       fmt::format("module-{:03}", d), 0));
    for (int f = 0; f < 100; f++)
      rows.push_back(file(fmt::format("module-{:03}/file-{:03}.cpp", d, f),
                          fmt::format("file-{:03}.cpp", f), 1));
  }
  return rows;
}

} // namespace

TEST(ten_thousand_rows_build_only_the_window) {
  Fixture f;
  f.rows = big_tree();
  CHECK(f.rows.size() == 10101);
  auto result = f.build();
  printf("  10k tree: built %zu of %zu visible\n", f.built.size(),
         result.visible_count);
  CHECK(result.visible_count == 10101);
  CHECK(f.built.size() >= 10);
  CHECK(f.built.size() <= 24);
  CHECK(f.built_id("section:changes"));
  CHECK(!f.built_id("module-099/file-099.cpp"));
  f.state.collapsed.insert("module-000/");
  auto collapsed_result = f.build();
  CHECK(collapsed_result.visible_count == 10001);
  CHECK(f.built.size() <= 24);
  CHECK(!f.built_id("module-000/file-000.cpp"));
}

TEST(deep_reveal_expands_ancestors_and_builds_the_row_first_frame) {
  Fixture f;
  f.rows = big_tree();
  f.rows.push_back(dir("src/", "src", 0));
  f.rows.push_back(dir("src/plugins/", "plugins", 1));
  f.rows.push_back(dir("src/plugins/ui/", "ui", 2));
  f.rows.push_back(dir("src/plugins/ui/tree/", "tree", 3));
  f.rows.push_back(
      file("src/plugins/ui/tree/virtual_tree.h", "virtual_tree.h", 4));
  f.rows.push_back(dir("vendor/", "vendor", 0));
  f.rows.push_back(file("vendor/kept.h", "kept.h", 1));
  f.state.collapsed = {"src/", "src/plugins/", "src/plugins/ui/",
                       "src/plugins/ui/tree/", "vendor/"};
  f.state.request_reveal("src/plugins/ui/tree/virtual_tree.h", true);
  auto result = f.build();
  CHECK(result.expansion_changed);
  CHECK(result.focus_changed);
  CHECK(f.state.focused_id == "src/plugins/ui/tree/virtual_tree.h");
  CHECK(f.state.selected_id == f.state.focused_id);
  CHECK(f.state.collapsed.size() == 1 && f.state.collapsed.contains("vendor/"));
  CHECK(f.built_id("src/plugins/ui/tree/virtual_tree.h"));
  CHECK(f.built_id("src/plugins/ui/tree/"));
  CHECK(!f.built_id("vendor/kept.h"));
  CHECK(f.h.context().has_focus(f.tree->id));
  // Visible position 10105, 28px rows, 280px view: the smallest scroll puts
  // its bottom on the viewport's bottom.
  CHECK_APPROX(f.scroll(), 10105.f * 28.f + 28.f - 280.f);
  const auto range = virtual_list_range(*f.tree);
  CHECK(range.visible_last - range.visible_first == 10);
  CHECK(f.infos.contains(10105) && f.infos.at(10105).selected);
  CHECK(f.infos.contains(10105) && f.infos.at(10105).focused);
  CHECK(f.infos.contains(10105) && f.infos.at(10105).depth == 4);
  // Already visible: revealing again does not move the view.
  f.state.request_reveal("src/plugins/ui/tree/virtual_tree.h");
  f.build();
  CHECK_APPROX(f.scroll(), 10105.f * 28.f + 28.f - 280.f);
  // An id that has not loaded stays pending, then lands when it appears.
  f.state.request_reveal("late.h");
  f.build();
  CHECK(f.state.pending_reveal_id == "late.h");
  f.rows.insert(f.rows.begin(), file("late.h", "late.h", 0));
  f.build();
  CHECK(f.state.focused_id == "late.h");
  CHECK_APPROX(f.scroll(), 0.f);
}

TEST(arrows_walk_sections_branches_and_parents) {
  Fixture f;
  f.rows = {{"section", "Changes", 0, false, false},
            dir("a/", "a", 0),
            file("a/one.cpp", "one.cpp", 1),
            file("a/two.cpp", "two.cpp", 1),
            file("b.cpp", "b.cpp", 0)};
  f.state.collapsed = {"a/"};
  f.build();
  using A = ui_test::TestInputAction;
  auto r = f.key(A::WidgetDown);
  CHECK(r.focus_changed && f.state.focused_id == "a/");
  auto r1 = f.key(A::WidgetRight);
  CHECK(r1.expansion_changed && r1.visible_count == 5);
  CHECK(f.state.focused_id == "a/");
  f.key(A::WidgetRight);
  CHECK(f.state.focused_id == "a/one.cpp");
  f.key(A::WidgetDown);
  CHECK(f.state.focused_id == "a/two.cpp");
  f.key(A::WidgetUp);
  CHECK(f.state.focused_id == "a/one.cpp");
  f.key(A::WidgetLeft);
  CHECK(f.state.focused_id == "a/");
  auto r2 = f.key(A::WidgetLeft);
  CHECK(r2.expansion_changed && r2.visible_count == 3);
  f.key(A::WidgetDown);
  CHECK(f.state.focused_id == "b.cpp");
  auto r3 = f.key(A::WidgetDown);
  CHECK(!r3.focus_changed && f.state.focused_id == "b.cpp");
  auto r4 = f.key(A::WidgetPress);
  CHECK(r4.activated_id == "b.cpp");
  f.key(A::WidgetUp);
  auto r5 = f.key(A::WidgetPress);
  CHECK(r5.expansion_changed && r5.visible_count == 5);
  CHECK(f.h.context().last_action == A::None);
  // Unfocused trees leave the keys alone.
  f.h.context().set_focus(f.h.context().ROOT);
  f.h.context().last_action = A::WidgetDown;
  f.build();
  CHECK(f.state.focused_id == "a/");
  CHECK(f.h.context().last_action == A::WidgetDown);
}

TEST(keyboard_movement_keeps_the_focused_row_in_the_window) {
  Fixture f;
  f.height = 84.f;
  for (int i = 0; i < 50; i++)
    f.rows.push_back(
        file(fmt::format("f{:02}", i), fmt::format("f{:02}", i), 0));
  f.state.focused_id = f.state.selected_id = "f00";
  f.build();
  for (int i = 0; i < 10; i++)
    f.key(ui_test::TestInputAction::WidgetDown);
  CHECK(f.state.focused_id == "f10");
  CHECK(f.built_id("f10"));
  CHECK_APPROX(f.scroll(), 10.f * 28.f + 28.f - 84.f);
  for (int i = 0; i < 10; i++)
    f.key(ui_test::TestInputAction::WidgetUp);
  CHECK(f.state.focused_id == "f00");
  CHECK_APPROX(f.scroll(), 0.f);
}

TEST(type_to_select_cycles_extends_and_skips_hidden_rows) {
  Fixture f;
  f.rows = {file("alpha.cpp", "alpha.cpp", 0),
            file("alpine.h", "alpine.h", 0),
            file("renderer.cpp", "renderer.cpp", 0),
            file("rendering.h", "Rendering.h", 0),
            dir("closed/", "closed", 0),
            file("closed/zebra.h", "zebra.h", 1),
            file("beta.cpp", "beta.cpp", 0)};
  f.state.collapsed = {"closed/"};
  f.state.focused_id = f.state.selected_id = "alpha.cpp";
  f.build();
  const auto type = [&](std::string_view text) {
    f.h.context().set_focus(f.tree->id);
    testing::test_input::detail::test_mode = true;
    testing::test_input::push_text(text);
    auto result = f.build();
    testing::test_input::detail::test_mode = false;
    return result;
  };
  type("a");
  CHECK(f.state.focused_id == "alpine.h");
  type("a");
  CHECK(f.state.focused_id == "alpha.cpp");
  f.state.type_last -= std::chrono::seconds(2);
  auto r = type("renderi");
  CHECK(r.focus_changed);
  CHECK(f.state.focused_id == "rendering.h");
  CHECK(f.state.selected_id == "rendering.h");
  f.state.type_last -= std::chrono::seconds(2);
  type("z");
  CHECK(f.state.focused_id == "rendering.h");
  f.state.type_last -= std::chrono::seconds(2);
  type("B");
  CHECK(f.state.focused_id == "beta.cpp");
}

TEST(clicks_select_activate_and_toggle_through_the_hit_path) {
  Fixture f;
  f.rows = {dir("a/", "a", 0), file("a/one.cpp", "one.cpp", 1),
            file("b.cpp", "b.cpp", 0)};
  f.build();
  click(f.h, f.entities.at(2));
  auto r = f.build();
  CHECK(f.state.focused_id == "b.cpp");
  CHECK(r.activated_id == "b.cpp");
  CHECK(f.h.context().has_focus(f.tree->id));
  click(f.h, f.entities.at(0));
  auto r6 = f.build();
  CHECK(r6.expansion_changed);
  CHECK(f.state.collapsed.contains("a/"));
  auto r7 = f.build();
  CHECK(r7.visible_count == 2);
  CHECK(!f.built_id("a/one.cpp"));
}

TEST(external_focus_and_selection_can_disagree) {
  Fixture f;
  f.rows = {file("open.cpp", "open.cpp", 0), file("cursor.cpp", "cursor.cpp", 0)};
  f.state.selected_id = "open.cpp";
  f.state.focused_id = "cursor.cpp";
  f.build();
  CHECK(f.infos.at(0).selected && !f.infos.at(0).focused);
  CHECK(f.infos.at(1).focused && !f.infos.at(1).selected);
  CHECK(f.tree->has<HasClickListener>());
  CHECK(f.tree->has<ConsumesDirectionalInput>());
  Entity &row = UICollectionHolder::getEntityForID(f.entities.at(0)).asE();
  CHECK(row.get<UIComponent>().skip_when_tabbing);
}

TEST(reveal_virtual_row_uses_measured_heights_gap_and_padding) {
  ImmTestHarness h;
  std::vector<size_t> built;
  Entity *list = nullptr;
  auto pair = mk(h.root(), 0);
  const auto build = [&] {
    h.begin_frame();
    built.clear();
    auto r = virtual_list(
        h.context(), pair, 100,
        [](size_t i) { return i % 2 ? 40.f : 10.f; },
        [&](size_t i, Entity &) { built.push_back(i); },
        ComponentConfig{}
            .with_size(ComponentSize{pixels(300), pixels(200)})
            .with_padding(Padding::Top(pixels(12)))
            .with_gap(pixels(4))
            .with_debug_name("measured"));
    list = &r.ent();
    h.layout_only();
  };
  reveal_virtual_row(deref(pair).first, 40);
  build();
  // 20 pairs of 50, 40 gaps of 4, 12 of padding, a 10px row in a 200px view.
  CHECK_APPROX(list->get<HasScrollView>().scroll_offset.y,
               12.f + 1000.f + 160.f + 10.f - 200.f);
  CHECK(std::find(built.begin(), built.end(), 40) != built.end());
}

TEST(default_rows_indent_by_depth) {
  ImmTestHarness h;
  std::vector<VirtualTreeRow> rows = {dir("a/", "a", 0),
                                      file("a/one.cpp", "one.cpp", 2)};
  VirtualTreeState state;
  virtual_tree(h.context(), mk(h.root(), 0), rows, state, {},
               ComponentConfig{}.with_size(
                   ComponentSize{pixels(300), pixels(120)}));
  h.layout_only();
  int labels = 0;
  float deepest_inset = 0.f;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "virtual_tree_row") {
      labels++;
      if (e->get<HasLabel>().label.find("one.cpp") != std::string::npos)
        deepest_inset = e->get<HasLabel>().text_inset.value_or(Vector2Type{}).x;
    }
  CHECK(labels == 2);
  CHECK_APPROX(deepest_inset, 40.f);
}

TEST(showcase_png) {
  ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  std::vector<VirtualTreeRow> rows;
  for (int d = 0; d < 100; d++) {
    rows.push_back(dir(fmt::format("module-{:03}/", d),
                       fmt::format("module-{:03}", d), 0));
    for (int i = 0; i < 100; i++)
      rows.push_back(file(fmt::format("module-{:03}/f{:03}.cpp", d, i),
                          fmt::format("file-{:03}.cpp", i), 1));
  }
  rows.push_back(dir("src/", "src", 0));
  rows.push_back(dir("src/plugins/", "plugins", 1));
  rows.push_back(dir("src/plugins/ui/", "ui", 2));
  const std::vector<std::string> names = {
      "component_config.h", "context.h", "imm_layout.h", "imm_virtual_list.h",
      "menu.h", "rendering.h", "systems.h", "theme.h", "tooltip.h",
      "tree_view.h"};
  for (const auto &name : names)
    rows.push_back(file("src/plugins/ui/" + name, name, 3));
  rows.push_back(file("src/plugins/ui/utilities.h", "utilities.h", 3));
  VirtualTreeState state;
  state.collapsed = {"src/", "src/plugins/", "src/plugins/ui/"};
  state.request_reveal("src/plugins/ui/tree_view.h", true);
  size_t built_count = 0;
  const auto build = [&] {
    h.begin_frame();
    built_count = 0;
    div(h.context(), mk(h.root(), 10),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(560), pixels(512)})
            .with_absolute_position(120, 44)
            .with_skip_grid_snap(true)
            .with_custom_background(Color{24, 27, 34, 255})
            .with_corner_radius(10.f)
            .with_border(Color{58, 64, 78, 255}, 1.f)
            .with_debug_name("panel"));
    div(h.context(), mk(h.root(), 11),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(500), pixels(30)})
            .with_absolute_position(148, 66)
            .with_skip_grid_snap(true)
            .with_label("src/plugins/ui/tree_view.h")
            .with_font_size(21.f)
            .with_custom_text_color(Color{235, 238, 245, 255})
            .with_custom_background(colors::transparent())
            .with_alignment(TextAlignment::Left));
    VirtualTreeConfig tc;
    tc.render_row = [&](Entity &row, size_t, const VirtualTreeRow &node,
                        const TreeRowInfo &info) {
      built_count++;
      auto cfg = ComponentConfig{}
                     .with_size(ComponentSize{percent(1.f), percent(1.f)})
                     .with_label(fmt::format(
                         "{}  {}", node.expandable ? (info.expanded ? "v" : ">") : " ",
                         node.label))
                     .with_font_size(18.f)
                     .with_alignment(TextAlignment::Left)
                     .with_text_inset(14.f + static_cast<float>(node.depth) * 22.f,
                                      0.f)
                     .with_custom_text_color(info.selected
                                                 ? Color{255, 255, 255, 255}
                                                 : Color{190, 197, 210, 255})
                     .with_skip_tabbing(true)
                     .with_ignore_pointer_events(true);
      if (info.selected)
        cfg.with_custom_background(Color{38, 92, 180, 255});
      else
        cfg.with_custom_background(colors::transparent());
      div(h.context(), mk(row, 0), cfg);
    };
    virtual_tree(h.context(), mk(h.root(), 0), rows, state, tc,
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(528), pixels(420)})
                     .with_absolute_position(136, 112)
                     .with_skip_grid_snap(true)
                     .with_custom_background(Color{24, 27, 34, 255})
                     .with_debug_name("showcase_tree"));
    h.layout_only();
  };
  build();
  CHECK(state.focused_id == "src/plugins/ui/tree_view.h");
  CHECK(built_count <= 30);
  const size_t first_built = built_count;
  build();
  div(h.context(), mk(h.root(), 12),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(500), pixels(24)})
          .with_absolute_position(148, 98 - 14)
          .with_skip_grid_snap(true)
          .with_label(fmt::format("{} rows, {} built after reveal",
                                  rows.size(), first_built))
          .with_font_size(15.f)
          .with_custom_text_color(Color{135, 145, 165, 255})
          .with_custom_background(colors::transparent())
          .with_alignment(TextAlignment::Left));
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{13, 15, 20, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  size_t selected = 0;
  for (size_t i = 0; i + 3 < capture->pixels.size(); i += 4)
    if (capture->pixels[i] == 38 && capture->pixels[i + 1] == 92 &&
        capture->pixels[i + 2] == 180)
      selected++;
  printf("  showcase: %zu rows built, %zu selected pixels\n", first_built,
         selected);
  CHECK(selected > 4000);
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/fh-003.png"));
  img.data = nullptr;
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("virtual tree");
  graphics::shutdown();
  return result;
}
