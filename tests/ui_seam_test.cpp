// Widgets meeting text and controls: the combinations no cluster could
// test alone, driven through the real frame systems where they matter.
#include "menu_driver.h"

#include <afterhours/src/plugins/ui/badge.h>
#include <afterhours/src/plugins/ui/breadcrumbs.h>
#include <afterhours/src/plugins/ui/tooltip.h>
#include <afterhours/src/plugins/ui/tree_view.h>

#include <array>
#include <string>
#include <cmath>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using menu_test_driver::MenuDriver;
using ui_test::ImmTestHarness;

namespace {
Entity *by_name(ImmTestHarness &h, const std::string &name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}
bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
int shadowed(ImmTestHarness &h) {
  int n = 0;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<HasShadow>() && e->has<UIComponent>() &&
        e->get<UIComponent>().was_rendered_to_screen)
      n++;
  return n;
}
} // namespace

TEST(a_submenu_carries_the_widget_rows_and_one_press_closes_it) {
  int custom_calls = 0;
  bool custom_lit = false;
  MenuItem recent;
  recent.label = "Recent: ledger.txt";
  recent.debug_name = "seam_recent";
  recent.height = 56.f;
  recent.shortcut = "Cmd+R";
  recent.render_row = [&](Entity &row, bool highlighted) {
    custom_calls++;
    custom_lit = highlighted;
    div(*EntityHelper::get_singleton_cmp<UIContext<ui_test::TestInputAction>>(),
        mk(row, 0),
        ComponentConfig{}
            .with_size({pixels(180), pixels(24)})
            .with_label("ledger.txt")
            .with_debug_name("seam_recent_title"));
  };
  MenuItem discard = MenuItem::destructive_item("Discard changes", "Cmd+D");
  discard.debug_name = "seam_discard";
  MenuItem parent = MenuItem::submenu(
      "Document",
      {recent, MenuItem::mixed("Italic in part of it", "Cmd+I"),
       MenuItem::sep(), discard});
  parent.debug_name = "seam_document";
  MenuDriver d({MenuItem{.label = "Open", .shortcut = "Cmd+O"}, parent},
               {100.f, 80.f},
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(260), pixels(30)})
                   .with_hard_shadow(6.f, 6.f));
  const EntityID trigger = d.entity("menu_trigger")->id;
  d.down();
  d.right();
  CHECK(d.levels() == 2);
  // The shadow belongs to each floating panel and to nothing inside one.
  CHECK(shadowed(d.h) == 2);
  CHECK(d.entity("menu_list")->has<HasShadow>());
  CHECK(d.entity("menu_submenu_1")->has<HasShadow>());

  Entity *custom = d.entity("seam_recent");
  Entity *danger = d.entity("seam_discard");
  CHECK(custom && danger && d.entity("seam_recent_title"));
  if (!custom || !danger)
    return;
  CHECK(custom_calls > 0);
  CHECK_APPROX(custom->get<UIComponent>().rect().height, 56.f);
  CHECK(!custom->has<HasLabel>() || custom->get<HasLabel>().label.empty());
  CHECK(custom->has<HasAccessibility>() &&
        custom->get<HasAccessibility>().name == "Recent: ledger.txt");
  // A caller-drawn row suppresses the library shortcut; the mixed and
  // destructive rows beside it keep theirs.
  CHECK(d.built("menu_submenu_1_shortcut_0") == nullptr);
  CHECK(d.built("menu_submenu_1_mark_1") != nullptr);
  CHECK(d.built("menu_submenu_1_shortcut_1") != nullptr);
  CHECK(d.built("menu_submenu_1_shortcut_3") != nullptr);
  const auto danger_ink = danger->get<HasLabel>().explicit_text_color;
  CHECK(danger_ink && same(*danger_ink, d.ctx().theme.error));
  // Accessories measure from the button's box, at the row's own height.
  const RectangleType mark = d.rect("menu_submenu_1_mark_1");
  const RectangleType mixed = d.rect("menu_submenu_1_item_1");
  CHECK_APPROX(mark.x, mixed.x);
  CHECK_APPROX(mark.y, mixed.y);
  CHECK_APPROX(mark.height, mixed.height);
  const RectangleType panel = d.rect("menu_submenu_1");
  CHECK(panel.height >= 56.f + 30.f + 7.5f + 30.f - 1.f);

  // Escape peels the submenu, then one outside press takes the rest and
  // gives focus back to the trigger through the return token.
  d.escape();
  CHECK(d.open && d.levels() == 1);
  d.press_at(760.f, 560.f);
  CHECK(!d.open && d.levels() == 0);
  d.release();
  d.frame();
  CHECK(!d.open);
  CHECK(d.ctx().focus_id == trigger);
  (void)custom_lit;
}

TEST(breadcrumbs_answer_through_the_generation_handle) {
  ImmTestHarness h;
  std::array<std::string_view, 4> labels{"Home", "Library", "Books", "Dune"};
  size_t current = 2;
  std::array<ElementResult, 2> stored;
  const auto build = [&] {
    h.begin_frame();
    auto result = breadcrumbs(h.context(), mk(h.root(), 0), labels, current);
    h.layout_only();
    return result;
  };
  stored[0] = build();
  CHECK(stored[0].live() && stored[0].as<int>() == 2);
  CHECK(!stored[1].live() && !stored[1].clicked());
  Entity *home = by_name(h, "breadcrumb_0");
  CHECK(home && home->has<HasClickListener>());
  if (!home)
    return;
  home->get<HasClickListener>().down = true;
  stored[0] = build();
  home->get<HasClickListener>().down = false;
  CHECK(stored[0] && stored[0].as<int>() == 0 && current == 0);
  CHECK(stored[0].ent().get<HasAccessibility>().role ==
        AccessibleRole::Group);
  stored[0].ent().cleanup = true;
  CHECK(!stored[0].live());
  CHECK(!stored[0].clicked() && !stored[0].dragging());
}

TEST(a_virtual_tree_reveals_through_the_scroll_model) {
  ImmTestHarness h;
  std::vector<VirtualTreeRow> rows;
  for (int i = 0; i < 200; i++)
    rows.push_back({fmt::format("row-{}", i), fmt::format("Row {}", i), 0,
                    false, true});
  VirtualTreeState state;
  Entity *tree = nullptr;
  std::vector<size_t> built;
  const auto build = [&] {
    h.begin_frame();
    built.clear();
    VirtualTreeConfig tc;
    tc.render_row = [&](Entity &, size_t index, const VirtualTreeRow &,
                        const TreeRowInfo &) { built.push_back(index); };
    auto result = virtual_tree(
        h.context(), mk(h.root(), 0), rows, state, tc,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(320), pixels(280)})
            .with_absolute_position(0, 0)
            .with_skip_grid_snap(true)
            .with_keyboard_scroll()
            .with_scroll_momentum()
            .with_scrollbar_visibility(ScrollbarVisibility::WhileActive)
            .with_scroll_marks({{2800.f, 0.f, Color{255, 0, 0, 255}, Axis::Y}})
            .with_debug_name("seam_tree"));
    tree = &result.ent();
    h.layout_only();
    return result;
  };
  build();
  auto &scroll = tree->get<HasScrollView>();
  CHECK(scroll.keyboard_scroll && scroll.scroll_momentum);
  CHECK(scroll.scroll_marks.size() == 1);
  CHECK(scroll.activity.seconds_since_activity > 1.f);
  // A fling is in flight when the reveal lands. The jump has to stop it,
  // or momentum would carry the cursor row away again.
  scroll.scroll_velocity.y = 900.f;
  scroll.scroll_target.y = 4000.f;
  state.request_reveal("row-150", true);
  build();
  CHECK(state.focused_id == "row-150");
  CHECK(std::find(built.begin(), built.end(), size_t{150}) != built.end());
  CHECK_APPROX(scroll.scroll_offset.y, scroll.scroll_target.y);
  CHECK_APPROX(scroll.scroll_offset.y, scroll.last_eased_offset.y);
  CHECK_APPROX(scroll.scroll_velocity.y, 0.f);
  CHECK(!scroll.scroll_gliding);
  CHECK_APPROX(scroll.activity.seconds_since_activity, 0.f);
  CHECK(h.context().has_focus(tree->id));
}

TEST(tooltip_style_sits_over_the_one_label_layout) {
  if (!EntityHelper::has_singleton<TooltipState>()) {
    auto &e = EntityHelper::createPermanentEntity();
    e.addComponent<TooltipState>();
    EntityHelper::registerSingleton<TooltipState>(e);
  }
  auto &state = *EntityHelper::get_singleton_cmp<TooltipState>();
  state.hovered = state.showing = -1;
  state.elapsed = 0.f;
  state.text.clear();

  ImmTestHarness h;
  // The harness stub ignores spacing, which would let this pass while the
  // tracking did nothing. Charge it per gap, the way raylib does.
  const auto face = [](std::string_view text, float size, float spacing) {
    return Vector2Type{static_cast<float>(text.size()) * size * 0.5f +
                           (text.empty() ? 0.f
                                         : spacing * (text.size() - 1)),
                       size};
  };
  set_measure_text_fn([face](const char *text, float size, float spacing) {
    return face(text ? text : "", size, spacing);
  });
  if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>()) {
    cache->set_measure_function(
        [face](std::string_view text, std::string_view, float size,
               float spacing) { return face(text, size, spacing); });
    cache->clear();
  }
  h.context().theme.tooltip_style = TooltipStyle{
      .corner_radius = 0.f,
      .background = Color{240, 220, 180, 255},
      .border = Color{40, 30, 20, 255}};
  // 109px at the historical spacing, inside the 110 the box leaves;
  // half an em of tracking is what pushes it out.
  const std::string title = "ledger1111";
  auto widget = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(120), pixels(24)})
                        .with_label(title)
                        .with_font_size(pixels(20))
                        .with_letter_spacing_em(0.5f)
                        .with_tabular_numbers()
                        .with_text_overflow(TextOverflow::Ellipsis)
                        .with_tooltip(title, 0.1f)
                        .with_tooltip_style(TooltipStyle{
                            .corner_radius = 12.f,
                            .border = Color{10, 120, 220, 255}}));
  h.render();
  const auto &label = widget.ent().get<HasLabel>();
  CHECK(label.truncated);
  CHECK(label.measured_text_width > 120.f);
  h.context().hot_id = widget.ent().id;
  UpdateTooltips<ui_test::TestInputAction> update;
  update.for_each_with(h.context_entity(), h.context(), 0.f);
  update.for_each_with(h.context_entity(), h.context(), 1.f);
  CHECK(state.is_showing() && state.text == title);
  // The widget changes the edge and corners; the theme still paints the box.
  const auto paint = ui::detail::resolve_tooltip_style(
      state.style, h.context().theme, RectangleType{0, 0, 200, 60});
  CHECK(same(paint.background, Color{240, 220, 180, 255}));
  CHECK(same(paint.border, Color{10, 120, 220, 255}));
  CHECK(paint.roundness > 0.f && paint.corners.all());
  set_measure_text_fn([](const char *text, float size, float) {
    return Vector2Type{
        static_cast<float>(std::string_view(text ? text : "").size()) *
            size * 0.5f,
        size};
  });
  if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>()) {
    cache->set_measure_function([](std::string_view text, std::string_view,
                                   float size, float) {
      return Vector2Type{static_cast<float>(text.size()) * size * 0.5f, size};
    });
    cache->clear();
  }
}

TEST(a_badge_on_a_button_straddles_the_box_corner) {
  ImmTestHarness h;
  h.begin_frame();
  // BadgeIconLab's own geometry: a 200x58 button at y=202, overlap 6.
  auto item = button(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(200), pixels(58)})
                         .with_absolute_position(98, 202)
                         .with_label("Inbox")
                         .with_debug_name("badge_nav_inbox"));
  auto mark = badge(h.context(), mk(item.ent()), 3,
                    ComponentConfig{}
                        .with_size(ComponentSize{children(), pixels(24)})
                        .with_min_width(pixels(24))
                        .with_skip_grid_snap()
                        .with_debug_name("badge_inbox"));
  h.layout_only();
  CHECK_APPROX(item.cmp().rect().y, 202.f);
  CHECK_APPROX(mark.cmp().rect().y, 196.f);
  CHECK_APPROX(mark.cmp().rect().x + mark.cmp().rect().width, 304.f);
}

TEST(a_capped_dropdown_keeps_its_triangle_and_its_focus) {
  ImmTestHarness h;
  std::vector<std::string> options;
  for (int i = 0; i < 20; i++)
    options.push_back(fmt::format("Option {}", i));
  size_t index = 0;
  Entity *holder = nullptr;
  const auto build = [&] {
    h.begin_frame();
    auto result = dropdown(
        h.context(), mk(h.root(), 0), options, index,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(220), pixels(30)})
            .with_absolute_position(100, 80)
            .with_dropdown_max_visible_rows(5)
            .with_debug_name("seam_dropdown"));
    holder = &result.ent();
    h.layout_only();
  };
  build();
  holder->get<HasDropdownState>().on = true;
  build();
  build();
  Entity *tray = by_name(h, "dropdown_options_tray");
  CHECK(tray && by_name(h, "dropdown_indicator") && by_name(h, "dropdown_value"));
  if (!tray)
    return;
  CHECK_APPROX(tray->get<UIComponent>().rect().height, 150.f);
  CHECK(h.context().focus_id == tray->id);
  // Focus dropped to nowhere isn't a person leaving; the tray retakes it
  // while the dropdown is the dismissal top.
  h.context().set_focus(h.context().ROOT);
  build();
  CHECK(holder->get<HasDropdownState>().on);
  CHECK(h.context().focus_id == tray->id);

}

TEST(an_empty_dropdown_keeps_the_drawn_mark) {
  ImmTestHarness empty_h;
  std::vector<std::string> none;
  size_t empty_index = 3;
  empty_h.begin_frame();
  dropdown(empty_h.context(), mk(empty_h.root(), 0), none, empty_index,
           ComponentConfig{}.with_size(ComponentSize{pixels(220), pixels(30)}));
  empty_h.layout_only();
  Entity *value = by_name(empty_h, "dropdown_value");
  CHECK(empty_index == 0 && value && by_name(empty_h, "dropdown_indicator"));
  if (value)
    CHECK(value->get<HasLabel>().label == "No options");
}

TEST(shaped_tooltip_radii_win_and_the_mask_still_applies) {
  Theme theme;
  theme.corner_curve = CornerCurve::Continuous;
  theme.tooltip_style = TooltipStyle{.corner_radius = 4.f,
                                     .background = Color{20, 30, 40, 255}};
  const auto paint = ui::detail::resolve_tooltip_style(
      TooltipStyle{.corner_radius = 30.f,
                   .rounded_corners = std::bitset<4>(0b1100),
                   .corner_radii = CornerRadii{18.f, 6.f, 12.f, 9.f}},
      theme, RectangleType{0, 0, 200, 60});
  CHECK(paint.shape.has_value());
  if (paint.shape) {
    CHECK(paint.shape->radii.tl == 18.f && paint.shape->radii.tr == 6.f);
    CHECK(paint.shape->radii.br == 0.f && paint.shape->radii.bl == 0.f);
    CHECK(paint.shape->curve == CornerCurve::Continuous);
  }
  CHECK(same(paint.background, Color{20, 30, 40, 255}));
  // An ordinary radius in a circular theme keeps the legacy call.
  theme.corner_curve = CornerCurve::Circular;
  CHECK(!ui::detail::resolve_tooltip_style(TooltipStyle{.corner_radius = 8.f},
                                           theme, {0, 0, 200, 60}).shape);
}

TEST(a_dashed_border_follows_four_continuous_corners) {
  const RectangleType rect{10, 10, 200, 120};
  const CornerShape shape{CornerRadii{48, 8, 36, 0}, CornerCurve::Continuous};
  std::vector<std::array<Vector2Type, 4>> quads;
  const float pattern[] = {16, 10};
  for_each_dashed_border_quad(rect, shape, 12, 4, pattern,
                              [&](const auto &q) { quads.push_back(q); });
  CHECK(!quads.empty());
  bool top_left_curve = false, square_bottom_left = false;
  for (const auto &q : quads)
    for (Vector2Type p : q) {
      CHECK(p.x >= 9.9f && p.x <= 210.1f && p.y >= 9.9f && p.y <= 130.1f);
      CHECK(std::isfinite(p.x) && std::isfinite(p.y));
      if (p.x > 12 && p.x < 55 && p.y > 12 && p.y < 55)
        top_left_curve = true;
      if (p.x < 11 && p.y > 129)
        square_bottom_left = true;
    }
  CHECK(top_left_curve);
  CHECK(square_bottom_left);
  // A pattern that inks everything covers every non-empty shaped station.
  std::vector<std::array<Vector2Type, 4>> solid;
  const float all[] = {100000, 1};
  for_each_dashed_border_quad(rect, shape, 12, 4, all,
                              [&](const auto &q) { solid.push_back(q); });
  CHECK(!solid.empty());
  CHECK(solid.size() <= rounded_outline(rect, shape, 12).count);
}

TEST(both_toggle_vocabularies_answer_through_one_style) {
  const ToggleStyle old{.track_w = 38, .track_h = 22, .pad = 2,
                        .knob_on = Color{1, 2, 3, 255}};
  const ToggleStyle named{.track_width = 76, .track_height = 36,
                          .padding = 5, .knob = Color{4, 5, 6, 255}};
  CHECK(old.width() == 38 && old.height() == 22 && old.inset() == 2);
  CHECK(named.width() == 76 && named.height() == 36 && named.inset() == 5);
  CHECK(same(*old.knob_color(true), Color{1, 2, 3, 255}));
  CHECK(same(*named.knob_color(false), Color{4, 5, 6, 255}));
  const auto merged = ComponentConfig{}.apply_overrides(
      ComponentConfig{}.with_toggle_style(named));
  CHECK(merged.toggle_style && merged.toggle_style->width() == 76);
}

TEST(an_animated_capped_dropdown_exits_inert_at_its_cap) {
  ImmTestHarness h;
  std::vector<std::string> options;
  for (int i = 0; i < 20; i++)
    options.push_back(fmt::format("Option {}", i));
  size_t index = 0;
  Entity *holder = nullptr;
  const auto build = [&] {
    h.begin_frame();
    auto result = dropdown(
        h.context(), mk(h.root(), 0), options, index,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(220), pixels(30)})
            .with_absolute_position(100, 80)
            .with_dropdown_max_visible_rows(5)
            .with_widget_motion()
            .with_debug_name("seam_animated_dropdown"));
    holder = &result.ent();
    h.layout_only();
  };
  const auto advance = [&](float dt) {
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<motion::HasTracks>())
        e->get<motion::HasTracks>().advance(dt);
  };
  build();
  holder->get<HasDropdownState>().on = true;
  build();
  advance(1.f);
  build();
  Entity *tray = by_name(h, "dropdown_options_tray");
  CHECK(tray && by_name(h, "dropdown_chevron"));
  if (!tray)
    return;
  CHECK_APPROX(tray->get<UIComponent>().rect().height, 150.f);
  CHECK(h.context().focus_id == tray->id);
  holder->get<HasDropdownState>().on = false;
  build();
  CHECK(tray->has<Inert>());
  CHECK_APPROX(tray->get<UIComponent>().rect().height, 150.f);
  advance(0.06f);
  build();
  CHECK(tray->get<HasOpacity>().value > 0.05f);
  CHECK(tray->get<HasOpacity>().value < 0.95f);
}

TEST(a_submenu_chain_fades_together_and_takes_no_clicks) {
  MenuItem danger = MenuItem::destructive_item("Discard", "Cmd+D");
  danger.debug_name = "seam_exit_danger";
  MenuItem parent = MenuItem::submenu("Document", {MenuItem::mixed("Partly"), danger});
  parent.debug_name = "seam_exit_document";
  MenuDriver d({MenuItem{.label = "Open"}, parent}, {100.f, 80.f},
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(240), pixels(30)})
                   .with_hard_shadow(6.f, 6.f),
               MenuMotion{.enter_seconds = 0.6f, .exit_seconds = 0.45f,
                          .from_scale = 0.8f});
  const EntityID trigger = d.entity("menu_trigger")->id;
  d.down();
  d.right();
  for (int i = 0; i < 45; i++)
    d.frame();
  CHECK(d.levels() == 2 && shadowed(d.h) == 2);
  d.press_at(760.f, 560.f);
  d.release();
  Entity *root = d.entity("menu_list");
  Entity *sub = d.entity("menu_submenu_1");
  CHECK(!d.open);
  CHECK(root && sub && d.entity("seam_exit_danger"));
  if (!root || !sub)
    return;
  CHECK(root->has<Inert>() && sub->has<Inert>());
  for (int i = 0; i < 8; i++)
    d.frame();
  CHECK(root->get<HasOpacity>().value > 0.f);
  CHECK(root->get<HasOpacity>().value < 0.9f);
  CHECK_APPROX(sub->get<HasOpacity>().value, root->get<HasOpacity>().value);
  const RectangleType row = d.rect("seam_exit_danger");
  d.press_at(row.x + row.width / 2, row.y + row.height / 2);
  d.release();
  CHECK(!d.chosen);
  CHECK(d.ctx().focus_id == trigger);
}

int main() { return ui_test::run_registered_tests("ui seam"); }
